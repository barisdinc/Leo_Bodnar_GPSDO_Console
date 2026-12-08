# Geliştirme notları

Kaldığımız yerden devam etmek için durum, çalışma şekli ve açık konular.

## Durum (2026-12-08)

Çalışan ve donanımda denenen:

- GPSDO ile USB bağlantısı (PIO-USB, PIO1), durum ve ayar okuma / yazma
- Panel (titreşimsiz: sadece değişen haneler yazılır), tuşlar, encoder
- LED1 GPS / LED2 PLL kilidi, LED3 güç, LED5 Wi-Fi (sabit: ağa bağlı, yanıp söner: AP)
- Frekans ayarı (1 Hz, kayan haneler), en yakın frekans önerisi, çift tıkla
  iki çıkış, akım sayfası
- Wi-Fi istemci / erişim noktası, ağ tarama, web arayüzü, web'den firmware

Son yüklenen firmware: `2026-12-08 10:05:55`. Bu sürümde:

- A/b sayfası: harften sonraki nokta = çıkış açık (PLL kilitliyse sabit,
  değilse yanıp söner); `02` / `05` gizli 10 Hz / 1 Hz hanelerini gösterir
  (ayar ekranı gibi). Normal ekran artık 100 Hz'e yuvarlamıyor, gerçek
  haneleri gösteriyor.
- Yeni koyu web arayüzü (ortak `/s.css`); etiketler "Port Led Blink",
  "Stop Blink", "Hesapla (Calculate)".

**Sıradaki iş (2026-12-08 bırakıldı):**

- Nokta ve `02` / `05` kaydırması cihaza yüklendi ama ön panelde gözle
  denenmedi: kontrol et.
- README fotoğrafları (`docs/photos/`): `panel-back.jpeg` ve
  `panel-arduino-test.jpeg` içinde Fince sigorta mektubu var (müşteri no.,
  adres). Repo herkese açılacaksa o bölgeler bulanıklaştırılmalı.
- `oled-prototype.jpeg` açıklaması ("7-segment'ten önce OLED denemesi")
  tahmin; doğru mu, kullanıcıya sorulmadı.

Donanım: 5 V panel ile 3.3 V Pico arasında seviye dönüştürücü var.
LED5 de cihazın nerede olduğunu söyler: sabitse ev ağında, yanıp sönüyorsa `TA-GPS`.

Tuşlar: `05` sol, `07` iptal, `02` sağ, `04` A/b, `06` encoder butonu
(`src/keys.h`).

## Günlük çalışma: web'den güncelleme

USB kablosu takmadan:

```sh
pio run -e picow
strings .pio/build/picow/firmware.bin | grep -E '^20[0-9]{2}-[0-9]{2}-[0-9]{2} '   # yüklenecek sürüm
curl -F "firmware=@.pio/build/picow/firmware.bin;filename=firmware.bin" http://<cihaz>/update
```

Yükleme ~20 sn sürer, cevap `Update Success! Rebooting...`. Sonra cihaz
yeniden başlar: açılış gösterisi + kayan yazı (~10 sn) + Wi-Fi bağlantısı
(en çok 20 sn) + gerekirse tarama ve erişim noktası. Yeni sürümü doğrula:

```sh
curl -s http://<cihaz>/api/status | grep -o '"fw":"[^"]*"'
```

### Cihaz güncellemeden sonra nerede?

Cihaz kayıtlı ağa **her zaman bağlanamıyor** (aşağıda açık konular). Bu
yüzden yeniden başladıktan sonra iki yerden birinde olur:

1. Ev ağında, DHCP adresinde (şu an genelde `192.168.50.251`).
2. `TA-GPS` erişim noktasında (`192.168.4.1`). Bilgisayarı `TA-GPS` ağına
   bağla. Cihaz erişim noktasına düşünce bilgisayar da otomatik olarak ev
   ağına dönebilir.

İkisini sırayla yoklayan döngü (NetworkManager):

```sh
for i in $(seq 1 20); do sleep 8
  if nmcli -t -f SSID dev wifi list --rescan yes | grep -q '^TA-GPS$'; then
    nmcli con up TA-GPS >/dev/null 2>&1
    curl -s -m 4 http://192.168.4.1/api/status | grep -o '"fw":"[^"]*"' && break
  fi
  nmcli con up <ev-ağı> >/dev/null 2>&1
  curl -s -m 4 http://192.168.50.251/api/status | grep -o '"fw":"[^"]*"' && break
done
```

Panelin IP sayfası da adresi gösterir (encoder ile A → b → IP).

### USB ile (yedek yol)

BOOTSEL'e basılı tutup Pico'yu USB'ye tak, `pio run -e picow -t upload`.
Seri log: `pio device monitor -b 115200` (açılışta 2 sn seri port beklenir;
Wi-Fi bağlantı adımları, `wifi:` satırları, join-state hex değeriyle yazılır).

## Mimari notları

- **Çekirdek 0:** açılış, Wi-Fi, web sunucusu, panel / konsol döngüsü.
- **Çekirdek 1:** PIO-USB host + TinyUSB HID. CYW43, `initVariant()`'ta PIO0
  ve DMA 0/1'i alıyor; PIO-USB bu yüzden PIO1'de ve boş bir DMA kanalında.
- **GPSDO durumu:** kesme raporları (~260/s) bazen duruyor; 2 sn rapor
  gelmezse saniyede bir GET_REPORT ile okunur.
- **PLL (Si5328):** iki çıkış ortak N1_HS'yi paylaşır. `gpsdo::find` iki
  frekansı tam üretir ya da başarısız olur; `gpsdo::find_near` bir çıkışı tam
  tutup diğerini en yakına getirir (aday sayısı sınırlı, Pico'da < ~1 sn).
  `tools/host_test.sh` ikisini de PC'de test eder.
- **Saklama:** EEPROM emülasyonu 256 bayt, Wi-Fi bilgisi 0. ofsette
  (`WIFI` imzası). LittleFS 1 MB, sadece OTA için.
- **printf:** `%f` yok; 64 bit değerler parçalanarak yazılır.

## Açık konular

- **Ev ağına bağlantı kararsız.** Bazen bağlanıyor, bazen join-state `0x0601`'de
  takılıp düşüyor (WPA anahtar değişimi tamamlanmıyor) ve cihaz erişim
  noktasına geçiyor. Olası nedenler: router WPA3 / WPA2-WPA3 karışık mod ya da
  zayıf sinyal. Denenecek: router'da sadece WPA2-AES, bağlanamazsa birkaç kez
  yeniden deneme (şu an tek deneme, 20 sn).
- `/update` şifresiz.
