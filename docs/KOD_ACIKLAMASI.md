# Kod nasıl çalışıyor

Bütün kod [fm-radyo.ino](../fm-radyo/fm-radyo.ino) içinde. Frekanslar tam sayı olarak, 0.1 MHz birimiyle tutulur: 93.4 MHz = `934`.

## I2C hattını bulma: `hatBul()`

D5/D6 ve D1/D2 çiftleri iki yönde de denenir. TEA5767 (0x60) ya da OLED (0x3C) cevap verirse o çift kullanılır. Kullanılmayan bir adres (0x21) de cevap veriyorsa hat bozuk sayılır ve o çift atlanır.

## TEA5767: `ayarla()` ve `durumOku()`

Modüle 5 bayt yazılır:

| Bayt | Değer | Anlamı |
|---|---|---|
| 1 | PLL üst 6 bit, gerekirse `0x80` | `0x80` sesi kapatır |
| 2 | PLL alt 8 bit | |
| 3 | `0xB0` | Üst yan enjeksiyon |
| 4 | `0x12` | 32768 Hz kristal, zayıf yayında stereo gürültüsünü azaltma |
| 5 | `0x00` | Avrupa, 50 µs |

PLL = 4 × (frekans + 225 kHz) / 32768

Okunan 5 bayttan stereo bilgisi (3. baytın üst biti) ve sinyal seviyesi (4. baytın üst 4 biti, 0–15) alınır. Seviye kaba olduğu için 8 okumanın ortalaması alınıp ayrıca süzülür. Boş frekansta bile yaklaşık 7 okunduğundan gösterge çubukları 7'den başlar.

## Pot: `potOku()` ve `potKonum()`

1. 48 okuma sıralanır, ortadaki 24'ünün ortalaması alınır. Temas sıçramaları böylece dışarıda kalır.
2. Değer 12 birimden çok değiştiyse pot çevriliyordur, hemen izlenir. Az değiştiyse yavaş süzülür.
3. Son kabul edilen konumdan yeterince uzaklaşmadıkça frekans değişmez. 2 saniye değişmeyince kilitlenir (`KILIT_SURE`). Kilidi açmak için potun 120 ms boyunca 18 birimden (yaklaşık 0.4 MHz), Wi-Fi açıkken 45 birimden uzakta kalması gerekir.
4. Pot durduktan 0.5 saniye sonra `yakinIstasyon()` 0.1 MHz yandaki bilinen istasyona ya da favoriye geçer.

Wi-Fi açılıp kapanınca pot okuması, pota dokunulmasa da yaklaşık 20 birim zıplar. Bu yüzden her geçişten sonraki 1.5 saniye (`AG_GECIS`) pot yok sayılır ve yeni okuma başlangıç kabul edilir. Kilitliyken tek adımda 150 birimden büyük sıçrama da kablo teması sayılır. Wi-Fi, frekans kilitli değilken açılıp kapanmaz.

Aynı `potKonum()` alarm ekranında 288 adımla (24 saat, 5'er dakika) kullanılır.

## Düğmeler: `dugmeOku()`

Değişimler arasında en az 40 ms aranır. Tek basış düğme bırakılınca sayılır; böylece iki düğmeye birlikte basmak tek basışlarla karışmaz. D7 `UZUN_BASIS` (1 saniye) boyunca basılı kalırsa bırakılması beklenmeden uzun basış sayılır ve `sesKapat()` çalışır.

## Parazit azaltma

FM modülü, yakınındaki dijital trafikten etkilenebilir. Kod iki kaynağı susturur:

- **Wi-Fi** (`agIsle()`): 30 dakikada bir açılır, saat ve hava alınınca kapanır; 25 saniyede sonuç alınamazsa vazgeçilir. Bilgi eksik kaldıysa 3 dakika sonra yeniden denenir.
- **I2C** (`SESSIZ_SURE`): 2.5 saniye dokunulmazsa sürekli ekran çizimi ve sinyal okuma durur. Ekran dakikada bir, saat değişince yenilenir.

Açılış animasyonu 6 saniye sürer, bu sırada ses kapalıdır. Wi-Fi de animasyonla birlikte başlatılır ki işinin çoğu sessizken bitsin.

## Saat ve hava

Saat NTP'den gelir. Hava, anahtar gerektirmeyen Open-Meteo servisinden alınır; `havaAl()` gelen JSON'dan yalnız gereken sayıları okur. Hava bilgisi 3 saatten eskiyse gösterilmez.

## Çalar saat

`alarmGeldi()` her yeni dakikada bir kez bakar; saat alarmla aynıysa sesi açar ve alarm istasyonuna geçer. Bu, alarmın kaydedildiği ya da sesin son kez `sesKapat()` ile kapatıldığı istasyondur. "GÜNAYDIN!" yazısı bir düğmeye basılana kadar, en çok 10 dakika kalır.

## Kalıcı bellek: `Kayit`

EEPROM'da son frekans, favoriler (küçükten büyüğe) ve alarm durur. İki imza değeri kaydın geçerli olup olmadığını gösterir; geçersizse varsayılanlar yazılır. Son frekans 5 saniye değişmeyince kaydedilir, böylece pot çevrilirken bellek yorulmaz. `sesKapat()` beklemeden kaydeder.

## Kablosuz yükleme: `otaModu()`

Açılışta D7 basılıysa radyo yerine bu bölüm çalışır. Radyo dinlenirken OTA kapalıdır, çünkü Wi-Fi'nin sürekli açık kalması gerekirdi.
