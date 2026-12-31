// FM radyo: NodeMCU ESP8266 + TEA5767 + 1.3" OLED (SH1106) + potansiyometre
// I2C: SDA D5, SCL D6 (bu kartta D1/D2 çalışmıyor; program uçları kendisi bulur). Pot orta ucu A0.
// Potun konumu doğrudan frekanstır: en sol 87.5, en sağ 108. Düğmeyle istasyon değişince pot çevrilene kadar beklenir.
// Düğme 1 (D7-G): sonraki favori. 1 saniye basılı tutunca ses kapanır, herhangi bir düğmeyle aynı istasyonda açılır
// Düğme 2 (D3-G, karttaki FLASH ile aynı): istasyonu favoriye ekle/çıkar. Açılışta basılı tutma, kart açılmaz.
// Kablosuz yükleme: FAVORİ (D7) basılıyken karta güç ver, ekranda IP çıkınca bırak.
// İki düğme birlikte: çalar saat. Pot saati ayarlar, D7 açar/kapar, D3 kaydeder.
// Alarm kurulunca ses kapanır; alarm saatinde ya da bir düğmeye basınca açılır.
#include <Arduino.h>
#include <ArduinoOTA.h>
#include <EEPROM.h>
#include <ESP8266HTTPClient.h>
#include <ESP8266WiFi.h>
#include <U8g2lib.h>
#include <Wire.h>
#include <time.h>
#include "secrets.h"

constexpr uint8_t TEA = 0x60, OLED = 0x3C, SONRAKI = D7, EKLE = D3;
constexpr int EN_AZ = 875, EN_COK = 1080;  // 0,1 MHz birimiyle

// Potun kullanılan aralığı (0-1023). Uçlarda pay var: sona gelmeden 87.5 ve 108'e ulaşılır
constexpr float POT_ALT = 20, POT_UST = 1000;
constexpr uint32_t KILIT_SURE = 2000;      // bu kadar ms değişmezse frekans kilitlenir
// Kilidi ancak potu gerçekten çevirmek açar (18 birim = yaklaşık 0,4 MHz). Wi-Fi açıkken okuma kaydığı için eşik büyür
constexpr float KILIT_ESIK = 18, KILIT_ESIK_AG = 45;
constexpr uint32_t AG_GECIS = 1500;        // Wi-Fi açılıp kapanınca pot okuması ~22 birim zıplar, bu süre yok sayılır

U8G2_SH1106_128X64_NONAME_F_HW_I2C ekran(U8G2_R0, U8X8_PIN_NONE);
int frekans = 0;
bool stereo = false, teaVar = false, ekranVar = false, kilitli = true;
uint8_t sinyal = 0;  // 0-15

struct Istasyon { uint16_t f; const char* ad; };
const Istasyon ADLAR[] = {
  {915, "METEOR FM"}, {918, "TRT HABER"}, {930, "DEVREK FM"},
  {934, "TRT TÜRKÜ"}, {964, "TRT NAĞME"}, {992, "TRT 3"},
  {1005, "ENERJİ FM"}, {1011, "TGRT FM"}, {1024, "TRT TÜRKÜ"},
  {1049, "TRT FM"},
};

constexpr int FAV_COK = 20;
struct Kayit {
  uint16_t imza, frekans, adet;
  uint16_t fav[FAV_COK];  // küçükten büyüğe
  uint16_t alarmImza, alarmDk, alarmF, alarmAcik;  // alarmDk: gece yarısından beri dakika
} kayit;
constexpr uint16_t IMZA = 0xF303, ALARM_IMZA = 0xA1A2;
bool sesKapali = false, alarmEkrani = false, calan = false;
int ayarDk = 0;
bool ayarAcik = true;

float ortSinyal = 0, enYuksek = 0;  // enYuksek: bu frekansa gelindiğinden beri
constexpr uint32_t UYKU_SURE = 60000;  // dokunulmazsa ekran koruyucu
bool uyuyor = false;
// I2C trafiği FM sesine kesik kesik parazit yapabilir: dokunulmayınca hat susar, ekran dakikada bir yenilenir
constexpr uint32_t SESSIZ_SURE = 2500;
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

bool ayarla(int f, bool sustur = false) {
  uint32_t pll = 4 * (f * 100000UL + 225000UL) / 32768;
  const uint8_t b[5] = {
    (uint8_t)(((pll >> 8) & 0x3F) | (sustur || sesKapali ? 0x80 : 0)), (uint8_t)pll,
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
const char HAVA[] = "http://api.open-meteo.com/v1/forecast?latitude=41.43&longitude=32.08&current=temperature_2m,relative_humidity_2m,weather_code,is_day&daily=weather_code,temperature_2m_max,temperature_2m_min&timezone=auto&forecast_days=2";  // Çaycuma
constexpr uint32_t AG_ARALIK = 30 * 60000UL, AG_TEKRAR = 3 * 60000UL;
int sicaklik = -100, nem = -1;  // -100 / -1: bilinmiyor
int havaKod = -1, yarinKod = -1, yarinCok = 0, yarinAz = 0;
bool gunduz = true;
uint32_t sicaklikZamani = 0;
bool agAcik = false;
uint32_t agGecis = 0;  // Wi-Fi'nin son açılma/kapanma anı

bool saatVar() { return time(nullptr) > 1700000000; }

bool havaAl() {
  WiFiClient istemci;
  HTTPClient http;
  http.setTimeout(3000);
  if (!http.begin(istemci, HAVA)) return false;
  int kod = http.GET();
  String c = kod == 200 ? http.getString() : String();
  http.end();
  int blok = c.indexOf("\"current\":{"), gunluk = c.indexOf("\"daily\":{");
  // Bloktan sayı okur; sira 1 ise dizinin ikinci değeri (yarın)
  auto sayi = [&](int b, const char* ad, int sira, float yoksa) {
    int i = b < 0 ? -1 : c.indexOf(String("\"") + ad + "\":", b);
    if (i < 0) return yoksa;
    i += strlen(ad) + 3;
    if (c[i] == '[') i++;
    if (sira) i = c.indexOf(',', i) + 1;
    return c.substring(i, i + 8).toFloat();
  };
  float derece = sayi(blok, "temperature_2m", 0, -100);
  if (derece == -100) { Serial.printf("[hava] alinamadi, kod %d\n", kod); return false; }
  sicaklik = lroundf(derece);
  nem = sayi(blok, "relative_humidity_2m", 0, -1);
  havaKod = sayi(blok, "weather_code", 0, -1);
  gunduz = sayi(blok, "is_day", 0, 1) > 0;
  yarinKod = sayi(gunluk, "weather_code", 1, -1);
  yarinCok = lroundf(sayi(gunluk, "temperature_2m_max", 1, 0));
  yarinAz = lroundf(sayi(gunluk, "temperature_2m_min", 1, 0));
  sicaklikZamani = millis();
  Serial.printf("[hava] %d C, nem %d, kod %d; yarin %d/%d, kod %d\n", sicaklik, nem, havaKod, yarinCok, yarinAz, yarinKod);
  return true;
}

void agIsle() {
  static uint32_t basladi = 0, sonraki = 0;
  static bool havaTamam = false;
  uint32_t simdi = millis();
  if (sicaklik != -100 && simdi - sicaklikZamani > 3 * 3600000UL) sicaklik = -100;  // bayat bilgiyi gösterme
  if (!agAcik) {
    if ((int32_t)(simdi - sonraki) < 0 || !kilitli) return;  // pot çevrilirken açma
    WiFi.forceSleepWake();
    delay(1);
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.begin(WIFI_SSID, WIFI_PASS);
    configTime("<+03>-3", "pool.ntp.org", "time.google.com");
    agAcik = true;
    agGecis = millis();
    havaTamam = false;
    basladi = simdi;
    return;
  }
  bool bagli = WiFi.status() == WL_CONNECTED;
  static bool denendi = false;
  if (!bagli) denendi = false;
  else if (!denendi) { denendi = true; havaTamam = havaAl(); }
  bool bitti = bagli && denendi && saatVar() && simdi - basladi > 6000;
  if (kilitli && (bitti || simdi - basladi > 25000)) {
    Serial.printf("[ag] %s, saat %s, hava %s\n", bagli ? "baglandi" : "BAGLANAMADI", saatVar() ? "var" : "YOK", havaTamam ? "var" : "YOK");
    WiFi.disconnect();
    WiFi.mode(WIFI_OFF);
    WiFi.forceSleepBegin();
    delay(1);
    agAcik = false;
    agGecis = millis();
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

uint32_t dakikaNo() { return saatVar() ? time(nullptr) / 60 : millis() / 60000; }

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

const uint8_t KALP[] PROGMEM = {0x36, 0x7F, 0x7F, 0x7F, 0x3E, 0x1C, 0x08};
const uint8_t ZIL[] PROGMEM = {0x08, 0x1C, 0x3E, 0x3E, 0x3E, 0x7F, 0x08};

// Hava simgesi, sol alt köşe (x, y). boy 1: 8 piksel, 2: 16 piksel. kod: WMO hava kodu
void havaSimge(int x, int y, int kod, bool gun, int boy) {
  if (kod < 0) return;
  bool kar = (kod >= 71 && kod <= 77) || kod == 85 || kod == 86;
  char h = kod <= 1 ? (gun ? 69 : 66) : kod == 2 ? 65 : kod <= 48 || kar ? 64 : 67;
  ekran.setFont(boy == 2 ? u8g2_font_open_iconic_weather_2x_t : u8g2_font_open_iconic_weather_1x_t);
  ekran.drawGlyph(x, kar ? y - 2 * boy : y, h);
  if (kar) for (int i = 0; i < 3; i++) ekran.drawBox(x + (1 + i * 5 / 2) * boy, y - boy - (i == 1 ? 0 : boy - 1), boy, boy);
}

void cizRadyo() {
  constexpr int SOL = 96;  // frekans ve ad bu genişliğe ortalanır
  char s[12];
  ekran.setFont(u8g2_font_5x7_tf);
  int sira = favSira(frekans);
  if (sira >= 0) {
    ekran.drawXBMP(0, 0, 7, 7, KALP);
    snprintf(s, sizeof s, "%d/%d", sira + 1, kayit.adet);
    ekran.drawStr(9, 7, s);
  }
  if (saatYaz(s, sizeof s)) ekran.drawStr(38, 7, s);
  if (sicaklik != -100) {
    snprintf(s, sizeof s, "%d°C", sicaklik);
    ekran.drawUTF8(79, 7, s);
    havaSimge(68, 8, havaKod, gunduz, 1);
  }
  if (kayit.alarmAcik) ekran.drawXBMP(105, 0, 7, 7, ZIL);
  ekran.setFont(u8g2_font_5x7_tf);
  if (!teaVar) ekran.drawStr(113, 7, "YOK");
  else {  // iç içe iki halka: stereo, tek halka: mono
    ekran.drawCircle(124, 3, 3);
    if (stereo) ekran.drawCircle(119, 3, 3);
  }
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

// Ekran koruyucu ve alarm ekranı: tarih, saat + hava, radyo, yarın. Yazı dakikada bir kayar, ekranda iz bırakmaz
void cizUyku() {
  static const char* const AY[] = {"Ocak", "Şubat", "Mart", "Nisan", "Mayıs", "Haziran", "Temmuz", "Ağustos", "Eylül", "Ekim", "Kasım", "Aralık"};
  static const char* const GUN[] = {"Pazar", "Pazartesi", "Salı", "Çarşamba", "Perşembe", "Cuma", "Cumartesi"};
  char s[48];
  int adim = dakikaNo() % 1000;
  int kay = adim * 2 % 5 - 2, y = adim % 3;
  auto orta = [&](int taban) {
    ekran.drawUTF8(max((128 - (int)ekran.getUTF8Width(s)) / 2 + kay, 0), taban + y, s);
  };
  const char* ad = adBul(frekans);
  bool saat = saatVar(), hava = sicaklik != -100;
  if (saat) {
    time_t t = time(nullptr);
    tm z;
    localtime_r(&t, &z);
    snprintf(s, sizeof s, "%d %s %s", z.tm_mday, AY[z.tm_mon], GUN[z.tm_wday]);
    ekran.setFont(u8g2_font_helvR08_te);
    orta(8);
    if (kayit.alarmAcik) ekran.drawXBMP(119 + kay, 1 + y, 7, 7, ZIL);
    snprintf(s, sizeof s, "%02d:%02d", z.tm_hour, z.tm_min);
  } else {
    snprintf(s, sizeof s, "%d.%d", frekans / 10, frekans % 10);
  }
  ekran.setFont(u8g2_font_logisoso20_tn);
  if (hava) {  // saat solda, hava sağda
    ekran.drawStr(8 + kay, 32 + y, s);
    havaSimge(76 + kay, 30 + y, havaKod, gunduz, 2);
    snprintf(s, sizeof s, "%d°C", sicaklik);
    ekran.setFont(u8g2_font_helvB08_te);
    ekran.drawUTF8(97 + kay, 21 + y, s);
    if (nem >= 0) {
      snprintf(s, sizeof s, "%%%d", nem);
      ekran.setFont(u8g2_font_helvR08_te);
      ekran.drawUTF8(97 + kay, 32 + y, s);
    }
  } else {
    orta(32);
  }
  if (calan) strlcpy(s, "GÜNAYDIN!", sizeof s);
  else if (sesKapali && !kayit.alarmAcik) strlcpy(s, "SES KAPALI", sizeof s);
  else if (sesKapali) snprintf(s, sizeof s, "ALARM %02d:%02d", kayit.alarmDk / 60, kayit.alarmDk % 60);
  else if (saat) snprintf(s, sizeof s, "%d.%d %s", frekans / 10, frekans % 10, ad ? ad : "MHz");
  else strlcpy(s, ad ? ad : "MHz", sizeof s);
  ekran.setFont(u8g2_font_helvB10_te);
  if (ekran.getUTF8Width(s) > 124) ekran.setFont(u8g2_font_helvB08_te);
  orta(47);
  if (hava && yarinKod >= 0) {  // "Çaycuma   Yarın [simge] 9/4°C"; sığmazsa yer adı düşer
    char d[16];
    snprintf(d, sizeof d, "%d/%d°C", yarinCok, yarinAz);
    ekran.setFont(u8g2_font_helvR08_te);
    int dEn = ekran.getUTF8Width(d);
    const char* sol = "Çaycuma  Yarın";
    int en = ekran.getUTF8Width(sol) + 13 + dEn;
    if (en > 124) { sol = "Yarın"; en = ekran.getUTF8Width(sol) + 13 + dEn; }
    int x = max((128 - en) / 2 + kay, 0);
    ekran.drawUTF8(x, 59 + y, sol);
    ekran.drawUTF8(x + en - dEn, 59 + y, d);
    havaSimge(x + en - dEn - 10, 60 + y, yarinKod, true, 1);
  } else if (hava) {
    ekran.setFont(u8g2_font_helvR08_te);
    strlcpy(s, "Çaycuma", sizeof s);
    orta(59);
  }
}

void cizAlarmAyar() {
  char s[8];
  ekran.drawXBMP(12, 2, 7, 7, ZIL);
  ekran.drawXBMP(109, 2, 7, 7, ZIL);
  ekran.setFont(u8g2_font_helvB08_te);
  ortala("ÇALAR SAAT", 10);
  snprintf(s, sizeof s, "%02d:%02d", ayarDk / 60, ayarDk % 60);
  ekran.setFont(u8g2_font_logisoso24_tn);
  ekran.drawStr(4, 44, s);
  ekran.setFont(u8g2_font_helvB08_te);
  const char* d = ayarAcik ? "AÇIK" : "KAPALI";
  if (ayarAcik) ekran.drawRBox(82, 23, 44, 16, 3);
  else ekran.drawRFrame(82, 23, 44, 16, 3);
  ekran.setDrawColor(ayarAcik ? 0 : 1);
  ekran.drawUTF8(104 - ekran.getUTF8Width(d) / 2, 35, d);
  ekran.setDrawColor(1);
  ekran.drawHLine(0, 51, 128);
  ekran.setFont(u8g2_font_5x7_tf);
  ekran.drawUTF8(0, 63, "FAVORI:AÇ/KAPA");
  ekran.drawPixel(27, 54);  // İ noktası, bu yazı tipinde yok
  ekran.drawStr(73, 63, "EKLE:KAYDET");
}

constexpr uint32_t ACILIS_SURE = 6000;  // ses bu sürede kapalı
// Açılışın t. milisaniyesi: harfler Mors koduyla birlikte iner, sonra FM RADYO ve yayın dalgaları gelir
void cizAcilis(uint32_t t) {
  static const char AD[] = "TA2CAY";
  static const char* const MORS[] = {"-", ".-", "..---", "-.-.", ".-", "-.--"};
  constexpr uint32_t HARF = 350;
  ekran.clearBuffer();
  ekran.setFont(u8g2_font_logisoso22_tr);
  int x = (128 - ekran.getStrWidth(AD)) / 2, mx = 2;
  for (int i = 0; i < 6 && t >= i * HARF; i++) {
    int gecen = t - i * HARF;
    char h[2] = {AD[i], 0}, on[8];
    strlcpy(on, AD, i + 1);
    int kalan = max(200 - gecen, 0);
    ekran.drawStr(x + (i ? ekran.getStrWidth(on) : 0), 27 - 27 * kalan / 200 * kalan / 200, h);
    int k = 0;
    for (const char* m = MORS[i]; *m; m++, k++) {
      int en = *m == '-' ? 6 : 2;
      if (gecen >= k * 60) ekran.drawBox(mx, 32, en, 3);
      mx += en + 2;
    }
    mx += 2;
  }
  constexpr uint32_t IKINCI = 6 * HARF + 150;
  if (t >= IKINCI) {
    int gecen = t - IKINCI, kalan = max(300 - gecen, 0);
    ekran.setFont(u8g2_font_helvB10_te);
    ortala("FM RADYO", 56 + 20 * kalan / 300);
    for (int i = 0; i < 3; i++) {
      if (gecen < 300 || (gecen - 300) / 150 % 5 <= i) continue;
      int r = 4 + i * 4;
      ekran.drawCircle(18, 51, r, U8G2_DRAW_UPPER_LEFT | U8G2_DRAW_LOWER_LEFT);
      ekran.drawCircle(109, 51, r, U8G2_DRAW_UPPER_RIGHT | U8G2_DRAW_LOWER_RIGHT);
    }
  }
  ekran.sendBuffer();
}
void acilisOynat() {
  uint32_t b = millis();
  while (millis() - b < ACILIS_SURE) {
    agIsle();  // Wi-Fi işi ses kapalıyken başlasın, paraziti duyulmasın
    cizAcilis(millis() - b);
    delay(5);
  }
}

void ciz() {
  ekran.clearBuffer();
  if (alarmEkrani) cizAlarmAyar();
  else if (uyuyor || calan) cizUyku();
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
  void guncelle() {
    bool b = !digitalRead(uc);
    if (b == basili || millis() - degisim < 40) return;
    basili = b;
    degisim = millis();
  }
} sonrakiDugme(SONRAKI), ekleDugme(EKLE);

constexpr uint32_t UZUN_BASIS = 1000;
// 0: yok, 1: D7, 2: D3, 3: ikisi birlikte, 4: D7 uzun. Kısa basış, düğme bırakılınca sayılır
uint8_t dugmeOku() {
  static bool bekle = false;  // işlendi, düğmeler bırakılana kadar yok say
  bool e1 = sonrakiDugme.basili, e2 = ekleDugme.basili;
  sonrakiDugme.guncelle();
  ekleDugme.guncelle();
  bool y1 = sonrakiDugme.basili, y2 = ekleDugme.basili;
  if (bekle) {
    if (!y1 && !y2) bekle = false;
    return 0;
  }
  if (y1 && y2) { bekle = true; return 3; }
  if (e1 && y1 && millis() - sonrakiDugme.degisim > UZUN_BASIS) { bekle = true; return 4; }
  return e1 && !y1 ? 1 : e2 && !y2 ? 2 : 0;
}

void alarmEkraniAc() {
  alarmEkrani = true;
  ayarDk = kayit.alarmDk;
  ayarAcik = true;
}
void alarmKaydet() {
  alarmEkrani = false;
  kayit.alarmDk = ayarDk;
  kayit.alarmAcik = ayarAcik;
  kayit.alarmF = frekans;
  kaydet();
  sesKapali = ayarAcik && saatVar();  // saat bilinmiyorsa alarm çalamaz, sesi kapatma
  ayarla(frekans);
  bildir(!ayarAcik ? "ALARM KAPALI" : sesKapali ? "İYİ GECELER" : "SAAT HENÜZ YOK");
}
// Sesi kapatır; istasyon hemen kaydedilir, sabah radyo da alarm da onunla açılır
void sesKapat() {
  sesKapali = true;
  kayit.frekans = kayit.alarmF = frekans;
  kaydet();
  ayarla(frekans);
  bildir("SES KAPALI");
}
// Alarm dakikası geldiyse bir kez true
bool alarmGeldi() {
  static uint32_t sonDk = 0;
  if (!saatVar()) return false;
  time_t t = time(nullptr);
  uint32_t dk = t / 60;
  if (dk == sonDk) return false;
  sonDk = dk;
  tm z;
  localtime_r(&t, &z);
  return kayit.alarmAcik && z.tm_hour * 60 + z.tm_min == kayit.alarmDk;
}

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

float potDeger = -1, potSon = -1;  // süzülmüş okuma; en son kabul edilen konum
float potEnAz = 1023, potEnCok = 0, oynaAz = 1023, oynaCok = 0;  // 'p' raporu için

void potOku() {
  uint16_t v[48];
  for (int i = 0; i < 48; i++) {  // sıralı ekle; uçtaki temas sıçramaları ortalamaya girmesin
    uint16_t x = analogRead(A0);
    int j = i;
    for (; j > 0 && v[j - 1] > x; j--) v[j] = v[j - 1];
    v[j] = x;
  }
  int toplam = 0;
  for (int i = 12; i < 36; i++) toplam += v[i];
  float ham = toplam / 24.0f;
  if (potDeger < 0 || fabsf(ham - potDeger) > 12) potDeger = ham;  // çevriliyor: hemen izle
  else potDeger += (ham - potDeger) * 0.3f;                       // duruyor: titremeyi süz
  if (potSon < 0) potSon = potDeger;
  potEnAz = min(potEnAz, potDeger); potEnCok = max(potEnCok, potDeger);
  oynaAz = min(oynaAz, potDeger); oynaCok = max(oynaCok, potDeger);
}

// Pot gerçekten çevrildiyse konumunu 0..adet-1 olarak verir, yoksa -1
int potKonum(int adet) {
  float adim = (POT_UST - POT_ALT) / (adet - 1);
  static uint32_t asim = 0;     // eşiğin aşıldığı an
  static float onceki = 0;
  float sicrama = fabsf(potDeger - onceki), fark = fabsf(potDeger - potSon);
  onceki = potDeger;
  // Wi-Fi geçişi ya da kablo teması (tek adımda büyük sıçrama): çevirme değil, yeni konumu başlangıç say
  if (millis() - agGecis < AG_GECIS || (kilitli && sicrama > 150)) {
    potSon = potDeger;
    asim = 0;
    return -1;
  }
  if (kilitli) {
    if (fark < (agAcik ? KILIT_ESIK_AG : KILIT_ESIK)) {
      asim = 0;
      potSon += (potDeger - potSon) * 0.002f;  // ısınma gibi yavaş kaymalar birikmesin
      return -1;
    }
    if (!asim) asim = millis();
    if (millis() - asim < 120) return -1;  // anlık sıçrama kilidi açmasın
    asim = 0;
  } else if (fark < max(adim * 0.7f, 2.5f)) {
    return -1;
  }
  potSon = potDeger;
  return constrain((int)lroundf((potDeger - POT_ALT) / adim), 0, adet - 1);
}

// Pot bir istasyonun 0,1 yanında bırakıldıysa istasyonun kendisi
int yakinIstasyon(int f) {
  if (adBul(f) || favSira(f) >= 0) return f;
  for (int k = -1; k <= 1; k += 2) if (adBul(f + k) || favSira(f + k) >= 0) return f + k;
  return f;
}

void ekraniYaz() {  // seri porttan 'e' gelince ekran görüntüsünü yollar
  Serial.print("[ekran] ");
  for (int i = 0; i < 1024; i++) Serial.printf("%02x", ekran.getBufferPtr()[i]);
  Serial.println();
}

void otaYaz(const char* a, const char* b) {
  Serial.printf("[ota] %s %s\n", a, b);
  if (!ekranVar) return;
  ekran.clearBuffer();
  ekran.setFont(u8g2_font_helvB08_te);
  ortala("KABLOSUZ YÜKLEME", 14);
  ortala(a, 36);
  ortala(b, 54);
  ekran.sendBuffer();
}
// Yükleme bekler; 5 dakika içinde gelmezse radyo normal açılır
void otaModu() {
  ayarla(918, true);  // ses kapalı
  otaYaz("Bağlanıyor...", "");
  WiFi.forceSleepWake();
  delay(1);
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  uint32_t b = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - b < 30000) delay(100);
  if (WiFi.status() != WL_CONNECTED) {
    otaYaz("Ağa bağlanamadı", "");
    delay(3000);
    ESP.restart();
  }
  ArduinoOTA.setHostname("fm-radyo");
  ArduinoOTA.setPassword(OTA_PASS);
  ArduinoOTA.onStart([] { otaYaz("Yükleniyor...", "Gücü kesme"); });
  ArduinoOTA.onEnd([] { otaYaz("Tamam", "Yeniden başlıyor"); });
  ArduinoOTA.onError([](ota_error_t) { otaYaz("Hata", "Tekrar denenebilir"); });
  ArduinoOTA.begin();
  otaYaz("Hazır", WiFi.localIP().toString().c_str());
  b = millis();
  while (millis() - b < 5 * 60000UL) { ArduinoOTA.handle(); delay(5); }
  ESP.restart();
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
  if (ekranVar) ekran.begin();
  if (!digitalRead(SONRAKI)) otaModu();
  if (kayit.imza != IMZA || kayit.adet > FAV_COK || kayit.frekans < EN_AZ || kayit.frekans > EN_COK) {
    kayit = {};
    kayit.imza = IMZA;
    kayit.frekans = 918;
    for (const Istasyon& i : ADLAR) kayit.fav[kayit.adet++] = i.f;
    kaydet();
  }
  if (kayit.alarmImza != ALARM_IMZA || kayit.alarmDk >= 1440 || kayit.alarmF < EN_AZ || kayit.alarmF > EN_COK) {
    kayit.alarmImza = ALARM_IMZA;
    kayit.alarmDk = 7 * 60;
    kayit.alarmF = kayit.frekans;
    kayit.alarmAcik = 0;
    kaydet();
  }
  frekans = kayit.frekans;
  ayarla(frekans, true);  // animasyonun paraziti duyulmasın
  if (ekranVar) acilisOynat();
  ayarla(frekans);
}

void loop() {
  static uint32_t sonCizim = 0, sonRapor = 0, sonBakis = 0, sonDegisim = 0, sonOlcum = 0;
  static uint32_t sonIslem = millis();

  static uint32_t sonDakika = 0;
  static bool sessizdi = false;
  bool sessiz = millis() - sonIslem > SESSIZ_SURE;
  bool dakikaBasi = dakikaNo() != sonDakika;
  sonDakika = dakikaNo();
  if (sessiz != sessizdi) Serial.printf("[hat] %s\n", sessiz ? "sessiz" : "canli");
  sessizdi = sessiz;

  // Lehimsiz iğnede temas gidip gelebilir: ekran her göründüğünde yeniden başlat
  if (sessiz ? dakikaBasi : millis() - sonBakis > 1000) {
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

  bool cizdir = false;
  static uint32_t calanBasi = 0;
  if (alarmGeldi()) {
    Serial.println("[alarm] caliyor");
    calan = true;
    calanBasi = millis();
    alarmEkrani = sesKapali = uyuyor = false;
    frekans = kayit.alarmF;
    ayarla(frekans);
    ortSinyal = enYuksek = 0;
    ekran.setContrast(255);
    cizdir = true;
  }
  if (calan && millis() - calanBasi > 10 * 60000UL) calan = false;

  // Denemek için: 1 2 3 düğme, 4 düğme 1 uzun, u uyku, e ekran görüntüsü, k bir sonraki dakikaya alarm, w71 hava kodu
  int c = Serial.read();
  int eski = frekans;
  static bool potla = false;  // son değişiklik pottan geldi
  bool ayarOynadi = false;
  potOku();
  uint8_t d = dugmeOku();
  if (c >= '1' && c <= '4') d = c - '0';
  if (calan) {
    if (d) calan = false;
    if (d == 4) sesKapat();
    potSon = potDeger;
  } else if (alarmEkrani) {
    int k = potKonum(288);  // 24 saat, 5'er dakika
    if (k >= 0) {
      ayarDk = k * 5;
      ayarOynadi = true;
      kilitli = false;
      sonDegisim = millis();
    }
    if (d == 1 || d == 4) ayarAcik = !ayarAcik;
    else if (d) alarmKaydet();
    else if (!ayarOynadi && millis() - sonIslem > 20000) { alarmEkrani = false; cizdir = true; }
  } else if (sesKapali) {  // gece: pot kıpırtısı sesi açmasın
    potSon = potDeger;
    if (d == 3) alarmEkraniAc();
    else if (d) {
      sesKapali = false;
      ayarla(frekans);
      bildir("SES AÇIK");
    }
  } else {
    int k = potKonum(EN_COK - EN_AZ + 1);
    if (k >= 0) {
      frekans = EN_AZ + k;
      potla = true;
    } else if (potla && !kilitli && millis() - sonDegisim > 500) {
      potla = false;
      frekans = yakinIstasyon(frekans);
    }
    if (d == 1) sonrakiFavori();
    else if (d == 2) favoriDegistir();
    else if (d == 3) alarmEkraniAc();
    else if (d == 4) sesKapat();
  }
  if (d) {  // düğmeden sonra pot, yeniden çevrilene kadar karışmasın
    potSon = potDeger;
    potla = false;
    kilitli = true;
  }
  if (c == 'k' && saatVar()) {
    time_t t = time(nullptr) + 60;
    tm z;
    localtime_r(&t, &z);
    ayarDk = z.tm_hour * 60 + z.tm_min;
    ayarAcik = true;
    alarmKaydet();
    cizdir = true;
  }
  if (c == 'w') { havaKod = yarinKod = Serial.parseInt(); cizdir = true; }
  bool degisti = frekans != eski;
  if (degisti || d || ayarOynadi) {
    if (uyuyor) {
      uyuyor = false;
      ekran.setContrast(255);
    }
    sonIslem = millis();
    cizdir = true;
  }
  if (!uyuyor && !calan && !alarmEkrani && (millis() - sonIslem > (sesKapali ? 5000 : UYKU_SURE) || c == 'u')) {
    uyuyor = true;
    ekran.setContrast(10);
    cizdir = true;
  }
  if (bildirim[0] && millis() - bildirimZamani > 1300) {
    bildirim[0] = 0;
    cizdir = true;
  }
  if (degisti) {
    Serial.printf("[frekans] %d -> %d, %s, pot %d\n", eski, frekans, d ? "dugme" : potla ? "pot" : "istasyona oturma", (int)potDeger);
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

  if (!sessiz && !uyuyor && millis() - sonOlcum > 300 && millis() - sonDegisim > 150) {
    int toplam = 0;  // 0-15'lik kaba ölçüyü ortalamayla incelt
    for (int i = 0; i < 8; i++) { durumOku(); toplam += sinyal; delay(2); }
    float o = toplam / 8.0f;
    ortSinyal = ortSinyal ? ortSinyal + (o - ortSinyal) * 0.3f : o;
    enYuksek = max(enYuksek, ortSinyal);
    sonOlcum = millis();
    cizdir = true;
  }
  if (cizdir || dakikaBasi || (!sessiz && millis() - sonCizim > 500)) {
    bool vardi = teaVar;
    durumOku();
    if (teaVar && !vardi) ayarla(frekans);  // modül sonradan takıldıysa
    if (ekranVar) ciz();
    sonCizim = millis();
  }

  if (c == 'p') {  // pot: şimdi, açılıştan beri uçlar, son 'p'den beri oynama
    Serial.printf("[pot] simdi %d, uclar %d-%d, oynama %d.%d, %d.%d MHz\n", (int)potDeger, (int)potEnAz, (int)potEnCok,
                  (int)(oynaCok - oynaAz), (int)((oynaCok - oynaAz) * 10) % 10, frekans / 10, frekans % 10);
    oynaAz = oynaCok = potDeger;
  }
  if (c == 'e') ekraniYaz();
  if (c == 'a') {  // a1500: açılışın 1500. ms karesini yolla
    cizAcilis(Serial.parseInt());
    ekraniYaz();
  }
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
  if (!sessiz && millis() - sonRapor > 2000) {
    Serial.printf("[durum] %d.%d MHz%s, favori %d/%d, sinyal %u/15, %s, pot %d, TEA5767 %s, OLED %s\n", frekans / 10,
                  frekans % 10, kilitli ? " KILITLI" : "", favSira(frekans) + 1, kayit.adet, sinyal, stereo ? "stereo" : "mono",
                  analogRead(A0), teaVar ? "var" : "YOK", ekranVar ? "var" : "YOK");
    sonRapor = millis();
  }
  delay(15);
}
