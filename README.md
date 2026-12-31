# TA2CAY ESP8266 OLED FM Radyo

**NodeMCU ESP8266 + TEA5767 FM alıcı + 1.3" SH1106 OLED + potansiyometre + 2 düğme**

Potu çevirerek istasyon arayan, favorileri hatırlayan, saati ve hava durumunu internetten alan, çalar saatli bir FM radyo. Tek bir `.ino` dosyası; TEA5767 ek kütüphane olmadan doğrudan I2C ile sürülür.

> *English summary:* An FM radio built on a NodeMCU ESP8266 with a TEA5767 tuner, a 1.3" SH1106 OLED, a potentiometer for analog-style tuning and two buttons. It stores up to 20 favourites, shows signal strength, gets time (NTP) and weather (Open-Meteo, no API key) over Wi-Fi, has an alarm clock, a screensaver and over-the-air updates. To keep the audio clean, Wi-Fi is on only briefly every 30 minutes and the I2C bus goes silent when the radio is not being touched. Code comments and docs are in Turkish.

## İçindekiler

- [Özellikler](#özellikler)
- [Malzemeler](#malzemeler)
- [Bağlantılar](#bağlantılar)
- [Kurulum ve yükleme](#kurulum-ve-yükleme)
- [Kullanım](#kullanım)
- [Kendine göre değiştirme](#kendine-göre-değiştirme)
- [Seri port komutları](#seri-port-komutları)
- [Sorun giderme](#sorun-giderme)
- [Klasör yapısı](#klasör-yapısı)

## Özellikler

- **87.5–108 MHz**, 0.1 MHz adım. Potun konumu doğrudan frekanstır: en sol 87.5, en sağ 108
- **İstasyona oturma**: pot bilinen bir istasyonun 0.1 MHz yanında bırakılırsa istasyona geçer
- **Frekans kilidi**: pot bırakıldıktan 2–2.5 saniye sonra frekans kilitlenir, pot belirgin çevrilene kadar kaymaz
- **20 favori**, kalıcı bellekte; son dinlenen istasyon da hatırlanır
- **Sinyal göstergesi**, stereo/mono işareti ve kayan frekans cetveli
- **Çalar saat**: kurulunca ses kapanır, saati gelince radyo açılır
- **Tek tuşla ses kapatma**: FAVORİ düğmesi 1 saniye basılı tutulur; radyo sonra aynı istasyonda açılır
- **Saat ve hava durumu**: sıcaklık, nem, hava simgesi ve yarının tahmini
- **Ekran koruyucu**: 1 dakika dokunulmazsa tarih, saat ve hava; yazı ekranda iz bırakmasın diye yer değiştirir
- **Parazit azaltma**: Wi-Fi yalnız kısa süre açılır, dokunulmayınca I2C hattı susar
- **Kablosuz yükleme** (OTA)
- Türkçe harfli ekran ve Mors kodlu açılış animasyonu

## Malzemeler

| Parça | Not |
|---|---|
| NodeMCU ESP8266 (ESP-12E, v2) | |
| TEA5767 FM alıcı modülü | I2C adresi 0x60 |
| 1.3" OLED, 128x64, I2C | SH1106 sürücülü, adresi 0x3C |
| Potansiyometre | İstasyon ayarı |
| 2 basmalı düğme | Direnç gerekmez, kartın içindeki pull-up kullanılır |
| Teleskopik anten | TEA5767 modülünün anten girişine bağlanır |
| USB beslemeli hoparlör | 5 V ile çalışır; sesi TEA5767 modülünün ses çıkışından alır |
| USB çoklayıcı | NodeMCU ve hoparlörü aynı 5 V kaynaktan besler |
| Jumper kablolar | |

## Bağlantılar

![Bağlantı şeması](docs/baglanti_semasi.svg)

| Parça | Uç | NodeMCU |
|---|---|---|
| OLED | VCC / GND / SCL / SDA | 3V / G / D6 / D5 |
| TEA5767 | + / GND / SCL / SDA | 3V / G / D6 / D5 |
| Düğme 1 (FAVORİ) | iki uç | D7 / G |
| Düğme 2 (EKLE) | iki uç | D3 / G |
| Pot | kenar / orta / öbür kenar | 3V / A0 / G |

**Anten:** Teleskopik anten TEA5767 modülünün anten girişine bağlanır.

**Ses:** Hoparlörün ses girişi TEA5767 modülünün ses çıkışına bağlanır, NodeMCU'dan ses geçmez. Radyoda ses ayarı yoktur.

**Besleme:** NodeMCU ve hoparlör, USB çoklayıcı üzerinden aynı 5 V kaynağa bağlanır. OLED ve TEA5767 ise NodeMCU'nun 3V ucundan beslenir.

Program I2C hattını D5/D6 ve D1/D2 uçlarında, iki yönde de kendisi arar. Karttaki mavi ışık yanıyorsa FM modülü bulunmuştur.

## Kurulum ve yükleme

1. Arduino IDE'de *Dosya > Tercihler > Ek kart yöneticisi adresleri* kısmına şunu ekle: `https://arduino.esp8266.com/stable/package_esp8266com_index.json`
2. *Kart yöneticisi*nden **esp8266**, *Kütüphane yöneticisi*nden **U8g2** kur. Denenen sürümler: esp8266 3.1.2, U8g2 2.36.19.
3. `fm-radyo/secrets.example.h` dosyasını aynı klasöre `secrets.h` adıyla kopyala. Wi-Fi adını, Wi-Fi şifresini ve kendi seçeceğin kablosuz yükleme şifresini yaz. ESP8266 yalnız 2.4 GHz ağlara bağlanır.
4. `fm-radyo/fm-radyo.ino` dosyasını aç, kart olarak **NodeMCU 1.0 (ESP-12E Module)** seç ve yükle.

Komut satırından:

```
arduino-cli compile -b esp8266:esp8266:nodemcuv2 fm-radyo
arduino-cli upload  -b esp8266:esp8266:nodemcuv2 -p COM4 fm-radyo
```

`COM4` yerine kendi portunu yaz.

### Kablosuz yükleme

1. FAVORİ düğmesi (D7) basılıyken karta güç ver, ekranda IP adresi çıkınca bırak.
2. Arduino IDE'de port olarak ağdaki **fm-radyo**yu seç ve yükle. Şifre, `secrets.h` içindeki `OTA_PASS`.

5 dakika içinde yükleme gelmezse radyo normal açılır.

## Kullanım

| Ne yapınca | Ne olur |
|---|---|
| Potu çevir | Frekans değişir |
| FAVORİ (D7) | Sonraki favoriye geçer, sondan başa döner |
| FAVORİ'yi 1 saniye basılı tut | Sesi kapatır |
| EKLE (D3) | İstasyonu favoriye ekler ya da çıkarır |
| İkisi birlikte | Çalar saat ayarını açar |

FAVORİ ile istasyon değişince, pot yeniden çevrilene kadar istasyon sabit kalır.

Pot bırakıldıktan 2–2.5 saniye sonra frekans kilitlenir; o frekansta yayın olması gerekmez. Kilidi açmak için potu yaklaşık 0.4 MHz'lik kadar çevir, sonra ince ayar yapılabilir. Wi-Fi açıkken yaklaşık 1 MHz'lik çevirmek gerekir.

### Sesi kapatma

FAVORİ düğmesini 1 saniye basılı tutunca "SES KAPALI" yazar ve istasyon hemen kaydedilir. İki düğmeden birine basınca ses aynı istasyonda açılır. Ses kapalıyken pot çalışmaz. Kartın gücü kesilip verilirse radyo sesli ve son istasyonda açılır.

### Çalar saat

1. İstediğin istasyondayken iki düğmeye birlikte bas. Alarm o istasyonla çalar; sonradan ses FAVORİ ile kapatılırsa o anda dinlenen istasyon geçerli olur.
2. Potla saati seç (5'er dakika).
3. D7 alarmı açıp kapatır, D3 kaydeder. 20 saniye dokunulmazsa kaydetmeden çıkar.
4. Alarm açık kaydedilince ses kapanır. Sesi erken açmak için bir düğmeye bas.
5. Saati gelince radyo açılır ve "GÜNAYDIN!" yazar. Bir düğmeye basınca yazı kalkar, radyo çalmaya devam eder.

Alarm kapatılana kadar her gün çalar. Saat internetten geldiği için kart açıldıktan sonra en az bir kez Wi-Fi'ye bağlanmış olmalıdır; olmadıysa "SAAT HENÜZ YOK" yazar ve sesi kapatmaz.

### Ekrandaki işaretler

| İşaret | Anlamı |
|---|---|
| Kalp ve `3/10` | Favori, listedeki sırası |
| Zil | Alarm açık |
| İç içe iki halka / tek halka | Stereo / mono |
| Asma kilit | Frekans kilitli, pot belirgin çevrilene kadar değişmez |
| `12.4/13.1` | Şimdiki sinyal / bu frekanstaki en yüksek sinyal (0–15) |
| Cetvelde kalın çizgi | Favori istasyon |

## Kendine göre değiştirme

Hepsi `fm-radyo/fm-radyo.ino` içinde.

- **İstasyon adları**: `ADLAR` tablosu. Frekans MHz × 10 yazılır, 91.5 için `915`. Tablodaki adlar Çaycuma içindir. İlk açılışta favoriler bu tablodan doldurulur.
- **Hava durumunun yeri**: `HAVA` adresindeki `latitude` ve `longitude`. Ekrandaki yer adı `cizUyku()` içinde.
- **Saat dilimi**: `configTime("<+03>-3", ...)`.
- **Açılış yazısı**: `cizAcilis()` içindeki `AD` ve `MORS`.
- **Süreler**: `UYKU_SURE` (ekran koruyucu), `SESSIZ_SURE` (hattın susması), `AG_ARALIK` (Wi-Fi aralığı).

## Seri port komutları

115200 baud.

| Komut | Ne yapar |
|---|---|
| `1` `2` `3` | FAVORİ, EKLE, ikisi birlikte |
| `4` | FAVORİ'ye uzun basış (ses kapatma) |
| `u` | Ekran koruyucuyu aç |
| `k` | Alarmı bir sonraki dakikaya kur ve kaydet |
| `p` | Potun değeri, uçları ve titremesi |
| `f` | Favorileri listele |
| `s934` | 93.4'ü favorilerden sil |
| `w71` | Hava simgesini dene (WMO kodu) |
| `e` | Ekran görüntüsünü onaltılık olarak yolla |
| `a1500` | Açılış animasyonunun 1500. milisaniyesini yolla |

## Sorun giderme

| Belirti | Bak |
|---|---|
| Kart açılmıyor | EKLE düğmesi (D3) açılışta basılı olmamalı |
| Mavi ışık yanmıyor, sağ üstte `YOK` | TEA5767'nin beslemesi ve D5/D6 kabloları |
| Ekran boş | OLED kabloları; ekranın SH1106 olduğundan emin ol (SSD1306 için `ekran` tanımı değişmeli) |
| Saat ve hava gelmiyor | `secrets.h` bilgileri, 2.4 GHz ağ. Seri portta `[ag]` satırı sonucu yazar; 3 dakikada bir yeniden dener |
| Pot uçlarda 87.5 ya da 108'e varmıyor | Seri portta `p` yaz, çıkan uçlara göre `POT_ALT` ve `POT_UST` değerlerini değiştir |
| Pot ters çalışıyor | Potun iki kenar kablosunu yer değiştir |
| 30 dakikada bir kısa parazit | O sırada Wi-Fi saat ve hava için açılıyor, en çok 25 saniye sürer |

## Klasör yapısı

```
fm-radyo/fm-radyo.ino        Radyonun bütün kodu
fm-radyo/secrets.example.h   Wi-Fi ve OTA bilgileri için örnek
docs/KOD_ACIKLAMASI.md       Kod nasıl çalışıyor
docs/GELISTIRME_GUNLUGU.md   Sürümler arasında ne değişti
docs/baglanti_semasi.svg     Bağlantı şeması
```

## Teşekkür

Ekran: [U8g2](https://github.com/olikraus/u8g2). Hava durumu verisi: [Open-Meteo](https://open-meteo.com/) (CC BY 4.0).

## Lisans

MIT. Ayrıntı: [LICENSE](LICENSE).
