// FM radyo: NodeMCU ESP8266 + TEA5767 + 1.3" OLED (SH1106) + potansiyometre
// I2C: SDA D5, SCL D6 (bu kartta D1/D2 çalışmıyor; program uçları kendisi bulur). Pot orta ucu A0.
// Pot yavaş çevrilince 0,1'er, hızlı çevrilince hızlı gider; sonuna dayanınca kaymayı sürdürür.
// Düğme 1 (D7-G): sonraki favori
// Düğme 2 (D3-G, karttaki FLASH ile aynı): istasyonu favoriye ekle/çıkar. Açılışta basılı tutma, kart açılmaz.
#include <Arduino.h>
#include <EEPROM.h>
#include <ESP8266HTTPClient.h>
#include <ESP8266WiFi.h>
#include <U8g2lib.h>
#include <Wire.h>
#include <time.h>
#include "secrets.h"

constexpr uint8_t TEA = 0x60, OLED = 0x3C, SONRAKI = D7, EKLE = D3;
constexpr int EN_AZ = 875, EN_COK = 1080;  // 0,1 MHz birimiyle

// Pot davranışı: 0,1 MHz için gereken pot hareketi (0-1023 üzerinden)
constexpr float INCE = 20, KABA = 5;
constexpr float YAVAS = 120, HIZLI = 500;  // pot hızı, birim/sn
constexpr uint32_t KILIT_SURE = 800;       // bu kadar ms değişmezse kilit simgesi çıkar

U8G2_SH1106_128X64_NONAME_F_HW_I2C ekran(U8G2_R0, U8X8_PIN_NONE);
int frekans = 0;
bool stereo = false, teaVar = false, ekranVar = false, kilitli = false;
uint8_t sinyal = 0;  // 0-15

struct Istasyon { uint16_t f; const char* ad; };
const Istasyon ADLAR[] = {
  {918, "TRT HABER"}, {930, "DEVREK FM"}, {934, "TRT TÜRKÜ"},
  {992, "TRT 3"}, {1005, "ENERJİ FM"}, {1024, "TRT TÜRKÜ"},
};

constexpr int FAV_COK = 20;
struct Kayit {
  uint16_t imza, frekans, adet;
  uint16_t fav[FAV_COK];  // küçükten büyüğe
} kayit;
constexpr uint16_t IMZA = 0xF303;

float ortSinyal = 0, enYuksek = 0;  // enYuksek: bu frekansa gelindiğinden beri
constexpr uint32_t UYKU_SURE = 60000;  // dokunulmazsa ekran koruyucu
bool uyuyor = false;
char bildirim[24] = "";
uint32_t bildirimZamani = 0;

bool varMi(uint8_t adres) {
  Wire.beginTransmission(adres);
  return Wire.endTransmission() == 0;
}

const uint8_t UCLAR[4][2] = {{D5, D6}, {D6, D5}, {D2, D1}, {D1, D2}};  // SDA, SCL
const char* const UC_ADI[4] = {"SDA=D5 SCL=D6", "SDA=D6 SCL=D5", "SDA=D2 SCL=D1", "SDA=D1 SCL=D2"};
bool hatBul() {
  for (int i = 0; i < 4; i++) {
    Wire.begin(UCLAR[i][0], UCLAR[i][1]);
    Wire.setClock(100000);
    // Olmayan adres de cevap veriyorsa hat bozuktur
    if (!varMi(0x21) && (varMi(TEA) || varMi(OLED))) {
      Serial.printf("[hat] %s\n", UC_ADI[i]);
      return true;
    }
    pinMode(UCLAR[i][0], INPUT_PULLUP);
    pinMode(UCLAR[i][1], INPUT_PULLUP);
  }
  return false;
}

bool ayarla(int f) {
  uint32_t pll = 4 * (f * 100000UL + 225000UL) / 32768;
  const uint8_t b[5] = {
    (uint8_t)((pll >> 8) & 0x3F), (uint8_t)pll,
    0xB0,   // üst yan enjeksiyon
    0x12,   // 32768 Hz kristal, zayıf yayında stereo gürültüsünü azalt
    0x00};  // Avrupa: 50 us
  Wire.beginTransmission(TEA);
  Wire.write(b, 5);
  return Wire.endTransmission() == 0;
}

void durumOku() {
  uint8_t b[5] = {};
  teaVar = Wire.requestFrom(TEA, (uint8_t)5) == 5;
  for (uint8_t& x : b) if (Wire.available()) x = Wire.read();
  stereo = teaVar && (b[2] & 0x80);
  sinyal = teaVar ? b[3] >> 4 : 0;
}

// Saat ve sıcaklık: Wi-Fi 30 dakikada bir kısa süre açılır, iş bitince kapanır (parazit yapmasın)
const char HAVA[] = "http://api.open-meteo.com/v1/forecast?latitude=41.43&longitude=32.08&current=temperature_2m";  // Çaycuma
constexpr uint32_t AG_ARALIK = 30 * 60000UL, AG_TEKRAR = 3 * 60000UL;
int sicaklik = -100;  // -100: bilinmiyor
uint32_t sicaklikZamani = 0;
bool agAcik = false;

bool saatVar() { return time(nullptr) > 1700000000; }

bool havaAl() {
  WiFiClient istemci;
  HTTPClient http;
  http.setTimeout(3000);
  if (!http.begin(istemci, HAVA)) return false;
  int kod = http.GET();
  String c = kod == 200 ? http.getString() : String();
  http.end();
  int i = c.indexOf("\"current\":");
  if (i >= 0) i = c.indexOf("\"temperature_2m\":", i);
  if (i < 0) { Serial.printf("[hava] alinamadi, kod %d\n", kod); return false; }
  sicaklik = lroundf(c.substring(i + 17).toFloat());
  sicaklikZamani = millis();
  Serial.printf("[hava] %d C\n", sicaklik);
  return true;
}

void agIsle() {
  static uint32_t basladi = 0, sonraki = 0;
  static bool havaTamam = false;
  uint32_t simdi = millis();
  if (sicaklik != -100 && simdi - sicaklikZamani > 3 * 3600000UL) sicaklik = -100;  // bayat bilgiyi gösterme
  if (!agAcik) {
    if ((int32_t)(simdi - sonraki) < 0) return;
    WiFi.forceSleepWake();
    delay(1);
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.begin(WIFI_SSID, WIFI_PASS);
    configTime("<+03>-3", "pool.ntp.org", "time.google.com");
    agAcik = true;
    havaTamam = false;
    basladi = simdi;
    return;
  }
  bool bagli = WiFi.status() == WL_CONNECTED;
  static bool denendi = false;
  if (!bagli) denendi = false;
  else if (!denendi) { denendi = true; havaTamam = havaAl(); }
  bool bitti = bagli && denendi && saatVar() && simdi - basladi > 6000;
  if (bitti || simdi - basladi > 25000) {
    Serial.printf("[ag] %s, saat %s, hava %s\n", bagli ? "baglandi" : "BAGLANAMADI", saatVar() ? "var" : "YOK", havaTamam ? "var" : "YOK");
    WiFi.disconnect();
    WiFi.mode(WIFI_OFF);
    WiFi.forceSleepBegin();
    delay(1);
    agAcik = false;
    denendi = false;
    sonraki = millis() + (saatVar() && havaTamam ? AG_ARALIK : AG_TEKRAR);
  }
}

bool saatYaz(char* s, size_t n) {
  if (!saatVar()) return false;
  time_t t = time(nullptr);
  tm z;
  localtime_r(&t, &z);
  snprintf(s, n, "%02d:%02d", z.tm_hour, z.tm_min);
  return true;
}

const char* adBul(int f) {
  for (const Istasyon& i : ADLAR) if (i.f == f) return i.ad;
  return nullptr;
}
int favSira(int f) {  // yoksa -1
  for (int i = 0; i < kayit.adet; i++) if (kayit.fav[i] == f) return i;
  return -1;
}
void kaydet() {
  EEPROM.put(0, kayit);
  EEPROM.commit();
}
void bildir(const char* yazi) {
  strlcpy(bildirim, yazi, sizeof bildirim);
  bildirimZamani = millis();
}
void ortala(const char* yazi, int y) {
  ekran.drawUTF8((128 - ekran.getUTF8Width(yazi)) / 2, y, yazi);
}

// Sağ sütun: anten göstergesi. Boş frekansta bile modül ~7 verdiği için çubuklar 7'den başlar
void cizAnten() {
  char s[12];
  for (int i = 0; i < 7; i++) {
    int boy = 4 + i * 2, x = 100 + i * 4;
    if (ortSinyal >= 6.5f + i) ekran.drawBox(x, 26 - boy, 3, boy);
    else ekran.drawHLine(x, 25, 3);
  }
  ekran.setFont(u8g2_font_helvB08_te);
  const char* k = ortSinyal < 0.1f ? "..." : ortSinyal < 8.5f ? "YOK" : ortSinyal < 11 ? "ZAYIF" : ortSinyal < 13 ? "İYİ" : "GÜÇLÜ";
  ekran.drawUTF8(128 - ekran.getUTF8Width(k), 36, k);
  ekran.setFont(u8g2_font_4x6_tr);
  // şimdiki / bu frekanstaki en yüksek
  snprintf(s, sizeof s, "%d.%d/%d.%d", (int)ortSinyal, (int)(ortSinyal * 10) % 10, (int)enYuksek, (int)(enYuksek * 10) % 10);
  ekran.drawStr(128 - ekran.getStrWidth(s), 44, s);
}

void cetvel() {
  constexpr int ADIM = 4;  // 0,1 MHz = 4 piksel
  ekran.setFont(u8g2_font_5x7_tn);
  ekran.drawHLine(0, 48, 128);
  for (int f = frekans - 18; f <= frekans + 18; f++) {
    if (f < EN_AZ || f > EN_COK) continue;
    int x = 64 + (f - frekans) * ADIM;
    ekran.drawVLine(x, 49, f % 10 == 0 ? 6 : f % 5 == 0 ? 4 : 2);
    if (favSira(f) >= 0) ekran.drawBox(x - 1, 49, 3, 6);  // favoriler kalın çizgi
    if (f % 10 == 0) {
      char s[5];
      snprintf(s, sizeof s, "%d", f / 10);
      ekran.drawStr(x - ekran.getStrWidth(s) / 2, 63, s);
    }
  }
  ekran.drawTriangle(60, 44, 69, 44, 64, 49);  // ibre
  ekran.drawVLine(64, 48, 7);
}

void cizRadyo() {
  static const uint8_t KALP[] PROGMEM = {0x36, 0x7F, 0x7F, 0x7F, 0x3E, 0x1C, 0x08};
  constexpr int SOL = 96;  // frekans ve ad bu genişliğe ortalanır
  char s[12];
  ekran.setFont(u8g2_font_5x7_tf);
  int sira = favSira(frekans);
  if (sira >= 0) {
    ekran.drawXBMP(0, 0, 7, 7, KALP);
    snprintf(s, sizeof s, "%d/%d", sira + 1, kayit.adet);
    ekran.drawStr(10, 7, s);
  }
  if (saatYaz(s, sizeof s)) ekran.drawStr(40, 7, s);
  if (sicaklik != -100) {
    snprintf(s, sizeof s, "%d°C", sicaklik);
    ekran.drawUTF8(94 - ekran.getUTF8Width(s), 7, s);
  }
  const char* tur = !teaVar ? "YOK" : stereo ? "STEREO" : "MONO";
  ekran.drawStr(128 - ekran.getStrWidth(tur), 7, tur);
  snprintf(s, sizeof s, "%d.%d", frekans / 10, frekans % 10);
  ekran.setFont(u8g2_font_logisoso22_tn);
  int en = ekran.getStrWidth(s), x = max((SOL - en - 20) / 2, 0);
  ekran.drawStr(x, 32, s);
  ekran.setFont(u8g2_font_6x10_tr);
  ekran.drawStr(x + en + 2, 32, "MHz");
  if (kilitli) {  // asma kilit
    ekran.drawBox(x + en + 7, 16, 7, 5);
    ekran.drawFrame(x + en + 8, 12, 5, 5);
  }
  if (const char* ad = adBul(frekans)) {
    ekran.setFont(u8g2_font_helvB08_te);
    ekran.drawUTF8(max((SOL - ekran.getUTF8Width(ad)) / 2, 0), 43, ad);
  }
  cizAnten();
  cetvel();
}

void cizUyku() {  // büyük saat; yazı yer değiştirir, ekranda iz bırakmaz
  char s[8], alt[40];
  int adim = millis() / 10000;
  int y = 28 + adim * 7 % 20, kay = adim * 5 % 13 - 6;
  const char* ad = adBul(frekans);
  bool saat = saatYaz(s, sizeof s);
  if (!saat) snprintf(s, sizeof s, "%d.%d", frekans / 10, frekans % 10);
  ekran.setFont(u8g2_font_logisoso24_tn);
  ekran.drawStr((128 - ekran.getStrWidth(s)) / 2 + kay, y, s);
  int n = 0;
  alt[0] = 0;
  if (saat) n = snprintf(alt, sizeof alt, "%d.%d", frekans / 10, frekans % 10);
  if (ad) n += snprintf(alt + n, sizeof alt - n, "%s%s", n ? " " : "", ad);
  if (sicaklik != -100) snprintf(alt + n, sizeof alt - n, "%s%d°C", n ? "  " : "", sicaklik);
  ekran.setFont(u8g2_font_helvB08_te);
  ekran.drawUTF8(constrain((128 - ekran.getUTF8Width(alt)) / 2 + kay, 0, 127), y + 14, alt);
}

void cizAcilis() {
  ekran.clearBuffer();
  ekran.drawRFrame(0, 0, 128, 64, 6);
  ekran.setFont(u8g2_font_logisoso22_tr);
  ortala("TA2CAY", 34);
  ekran.setFont(u8g2_font_helvB10_te);
  ortala("FM RADYO", 54);
  ekran.sendBuffer();
}

void ciz() {
  ekran.clearBuffer();
  if (uyuyor) cizUyku();
  else cizRadyo();
  if (bildirim[0]) {
    ekran.setDrawColor(0);
    ekran.drawBox(0, 45, 128, 19);
    ekran.setDrawColor(1);
    ekran.drawRFrame(5, 46, 118, 18, 3);
    ekran.setFont(u8g2_font_helvB08_te);
    ortala(bildirim, 59);
  }
  ekran.sendBuffer();
}

struct Dugme {
  uint8_t uc;
  bool basili = false;
  uint32_t degisim = 0;
  explicit Dugme(uint8_t u) : uc(u) {}
  bool basildi() {  // her basışta bir kez true
    bool b = !digitalRead(uc);
    if (b == basili || millis() - degisim < 40) return false;
    basili = b;
    degisim = millis();
    return b;
  }
} sonrakiDugme(SONRAKI), ekleDugme(EKLE);

void favoriDegistir() {
  int sira = favSira(frekans);
  if (sira >= 0) {
    for (int i = sira; i < kayit.adet - 1; i++) kayit.fav[i] = kayit.fav[i + 1];
    kayit.adet--;
    bildir("FAVORİDEN ÇIKTI");
  } else if (kayit.adet >= FAV_COK) {
    bildir("FAVORİLER DOLU");
    return;
  } else {
    int i = kayit.adet++;
    for (; i > 0 && kayit.fav[i - 1] > frekans; i--) kayit.fav[i] = kayit.fav[i - 1];
    kayit.fav[i] = frekans;
    bildir("FAVORİYE EKLENDİ");
  }
  kaydet();
}

void sonrakiFavori() {
  if (!kayit.adet) { bildir("FAVORİ YOK"); return; }
  int yeni = kayit.fav[0];  // listenin sonundan başa döner
  for (int i = 0; i < kayit.adet; i++) if (kayit.fav[i] > frekans) { yeni = kayit.fav[i]; break; }
  frekans = yeni;
}

bool kaymaIzni = false;  // pot sona çevrilince açılır, düğmeye basınca kapanır

// Potu okur, frekans değiştiyse true
bool potIsle() {
  static float onceki = -1, yer = 0, hiz = 0;
  static uint32_t sonOkuma = 0, sonKayma = 0;
  static bool kilitliydi = false;
  int toplam = 0, enAz = 1023, enCok = 0;
  for (int i = 0; i < 32; i++) {
    int v = analogRead(A0);
    toplam += v; enAz = min(enAz, v); enCok = max(enCok, v);
  }
  if (enCok - enAz > 80) return false;  // temas sıçraması, sayma
  float ham = toplam / 32.0f;
  uint32_t simdi = millis();
  if (onceki < 0 || fabsf(ham - onceki) > 300) {  // ilk okuma ya da kopup gelen tel
    onceki = yer = ham;
    sonOkuma = simdi;
    return false;
  }
  hiz += (fabsf(ham - onceki) * 1000 / max(simdi - sonOkuma, (uint32_t)1) - hiz) * 0.5f;
  onceki = ham;
  sonOkuma = simdi;

  // Adım dolmadan frekans oynamaz: titreme ve ufak dokunuşlar etkisiz
  // Kilitlenince sayacı ortala: birikmiş küçük oynamalar frekansı atlatmasın
  if (kilitli && !kilitliydi) yer = ham;
  kilitliydi = kilitli;
  float oran = kilitli ? 0 : constrain((hiz - YAVAS) / (HIZLI - YAVAS), 0.0f, 1.0f);
  float adim = INCE + (KABA - INCE) * oran;
  int kay = (int)((ham - yer) / adim);
  if (kay) yer += kay * adim;
  bool sonda = ham < 12 || ham > 1012;
  if (!sonda) kaymaIzni = false;
  else if (kay) kaymaIzni = true;
  if (kaymaIzni && simdi - sonKayma > 200) {  // sona dayandı
    kay += ham < 12 ? -1 : 1;
    sonKayma = simdi;
  }
  int yeni = constrain(frekans + kay, EN_AZ, EN_COK);
  if (yeni == frekans) return false;
  frekans = yeni;
  return true;
}

void ekraniYaz() {  // seri porttan 'e' gelince ekran görüntüsünü yollar
  Serial.print("[ekran] ");
  for (int i = 0; i < 1024; i++) Serial.printf("%02x", ekran.getBufferPtr()[i]);
  Serial.println();
}

void setup() {
  Serial.begin(115200);
  delay(300);
  WiFi.mode(WIFI_OFF);  // Wi-Fi FM alıcısına parazit yapmasın
  WiFi.forceSleepBegin();
  pinMode(SONRAKI, INPUT_PULLUP);
  pinMode(EKLE, INPUT_PULLUP);
  pinMode(LED_BUILTIN, OUTPUT);
  digitalWrite(LED_BUILTIN, HIGH);  // sönük
  EEPROM.begin(sizeof kayit);
  EEPROM.get(0, kayit);
  hatBul();
  teaVar = varMi(TEA);
  ekranVar = varMi(OLED);
  Serial.printf("\n[acilis] OLED %s, TEA5767 %s\n", ekranVar ? "var" : "YOK", teaVar ? "var" : "YOK");
  ekran.setBusClock(200000);
  if (ekranVar) {
    ekran.begin();
    cizAcilis();
  }
  uint32_t acilis = millis();
  if (kayit.imza != IMZA || kayit.adet > FAV_COK || kayit.frekans < EN_AZ || kayit.frekans > EN_COK) {
    kayit = {};
    kayit.imza = IMZA;
    kayit.frekans = 918;
    for (const Istasyon& i : ADLAR) kayit.fav[kayit.adet++] = i.f;
    kaydet();
  }
  frekans = kayit.frekans;
  ayarla(frekans);
  while (millis() - acilis < 2000) delay(10);
}

void loop() {
  static uint32_t sonCizim = 0, sonRapor = 0, sonBakis = 0, sonDegisim = 0, sonIslem = 0, sonOlcum = 0;

  // Lehimsiz iğnede temas gidip gelebilir: ekran her göründüğünde yeniden başlat
  if (millis() - sonBakis > 1000) {
    if (!teaVar) hatBul();
    bool var = varMi(OLED);
    if (var && !ekranVar) {
      ekran.begin();
      ekran.setContrast(uyuyor ? 10 : 255);
    }
    ekranVar = var;
    digitalWrite(LED_BUILTIN, varMi(TEA) ? LOW : HIGH);  // mavi ışık = FM modülü bağlı
    sonBakis = millis();
  }

  agIsle();

  int c = Serial.read();  // denemek için: 1 2 düğme, u uyku, e ekran görüntüsü
  int eski = frekans;
  potIsle();
  bool b1 = sonrakiDugme.basildi() || c == '1', b2 = ekleDugme.basildi() || c == '2';
  if (b1 || b2) kaymaIzni = false;
  if (b1) sonrakiFavori();
  if (b2) favoriDegistir();
  bool degisti = frekans != eski, cizdir = false;
  if (degisti || b1 || b2) {
    if (uyuyor) {
      uyuyor = false;
      ekran.setContrast(255);
    }
    sonIslem = millis();
    cizdir = true;
  }
  if (!uyuyor && (millis() - sonIslem > UYKU_SURE || c == 'u')) {
    uyuyor = true;
    ekran.setContrast(10);
    cizdir = true;
  }
  if (bildirim[0] && millis() - bildirimZamani > 1300) {
    bildirim[0] = 0;
    cizdir = true;
  }
  if (degisti) {
    ayarla(frekans);
    ortSinyal = enYuksek = 0;
    kilitli = false;
    sonDegisim = millis();
  } else if (!kilitli && millis() - sonDegisim > KILIT_SURE) {
    kilitli = true;
    cizdir = true;
  }
  // Son istasyonu hatırla
  if (kayit.frekans != frekans && millis() - sonDegisim > 5000) {
    kayit.frekans = frekans;
    kaydet();
  }

  if (!uyuyor && millis() - sonOlcum > 300 && millis() - sonDegisim > 150) {
    int toplam = 0;  // 0-15'lik kaba ölçüyü ortalamayla incelt
    for (int i = 0; i < 8; i++) { durumOku(); toplam += sinyal; delay(2); }
    float o = toplam / 8.0f;
    ortSinyal = ortSinyal ? ortSinyal + (o - ortSinyal) * 0.3f : o;
    enYuksek = max(enYuksek, ortSinyal);
    sonOlcum = millis();
    cizdir = true;
  }
  if (cizdir || millis() - sonCizim > 500) {
    bool vardi = teaVar;
    durumOku();
    if (teaVar && !vardi) ayarla(frekans);  // modül sonradan takıldıysa
    if (ekranVar) ciz();
    sonCizim = millis();
  }

  if (c == 'e') ekraniYaz();
  if (c == 's') {  // s934: favoriden sil
    int sira = favSira(Serial.parseInt());
    if (sira >= 0) {
      for (int i = sira; i < kayit.adet - 1; i++) kayit.fav[i] = kayit.fav[i + 1];
      kayit.adet--;
      kaydet();
    }
    c = 'f';
  }
  if (c == 'f') {
    Serial.print("[favoriler]");
    for (int i = 0; i < kayit.adet; i++) Serial.printf(" %u", kayit.fav[i]);
    Serial.println();
  }
  if (millis() - sonRapor > 2000) {
    Serial.printf("[durum] %d.%d MHz%s, favori %d/%d, sinyal %u/15, %s, pot %d, TEA5767 %s, OLED %s\n", frekans / 10,
                  frekans % 10, kilitli ? " KILITLI" : "", favSira(frekans) + 1, kayit.adet, sinyal, stereo ? "stereo" : "mono",
                  analogRead(A0), teaVar ? "var" : "YOK", ekranVar ? "var" : "YOK");
    sonRapor = millis();
  }
  delay(15);
}
