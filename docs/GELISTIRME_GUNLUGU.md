# Geliştirme günlüğü

Sürümlerin kodu git geçmişindedir.

## 31.12.2026

Seri port komutlarıyla cihazda denendi.

- **Ses kapatma**: FAVORİ düğmesi 1 saniye basılı tutulunca ses kapanıyor, bir düğmeye basınca aynı istasyonda açılıyor.
- **Son istasyon**: Ses kapatılırken istasyon hemen kaydediliyor; radyo da kurulu alarm da onunla açılıyor.
- **Frekansın kendi kendine kayması giderildi**: Wi-Fi kapanınca pot okuması yaklaşık 20 birim (0.4 MHz) zıplıyor, kod bunu pot çevrildi sanıyordu. Kilit yeniden yazıldı; Wi-Fi kapanırken frekansın sabit kaldığı cihazda ölçüldü.
- **Açılış** 4 saniyeden 6 saniyeye çıktı, Wi-Fi bu sırada başlıyor.
- **I2C hattı** 4 yerine 2.5 saniye sonra susuyor.
- Frekans değişince seri porta nedeni yazılıyor: `[frekans]`.

## 30.12.2026

Bu sürümde parazitin geçtiği ve çalar saatin düzgün çalıştığı cihazda denendi.

- **Parazit azaltma**: 4 saniye dokunulmayınca I2C hattı susuyor, ekran dakikada bir yenileniyor. Önceki sürümde ekran sürekli, yarım saniyede bir çiziliyordu.
- **Pot baştan yazıldı**: Önceden pot çevirme hızına göre frekansı kaydırıyordu. Artık konumu doğrudan frekans; titreme süzülüyor ve yakındaki istasyona oturuyor.
- **Çalar saat** eklendi, iki düğmeye birlikte basınca açılıyor.
- **Kablosuz yükleme** eklendi.
- **Hava durumu**: sıcaklığın yanına nem, hava simgesi ve yarının tahmini geldi.
- **Ekran koruyucu** tarih, saat, hava ve istasyonu birlikte gösteriyor.
- **Açılış**: Mors kodlu TA2CAY animasyonu, bu sırada ses kapalı.
- **Yeni istasyon adları**: Meteor FM, TRT Nağme, TGRT FM, TRT FM.

## 29.12.2026

İlk çalışan sürüm: potla ayar, favoriler, sinyal göstergesi, frekans cetveli, saat, sıcaklık, büyük saatli ekran koruyucu. Wi-Fi bu sürümde de yalnız kısa süre açılıyordu.
