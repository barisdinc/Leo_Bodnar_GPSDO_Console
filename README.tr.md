# GPSDO Console

[English](README.md) | **Türkçe**

Raspberry Pi Pico W + ZLG7289A 7-segment/tuş paneli + EC-11 encoder + Wi-Fi ile
Leo Bodnar **GPS Reference Clock** (USB `1dd2:2210`, iki çıkışlı model) için
bağımsız kontrol paneli. Bilgisayar gerekmez: frekanslar ve çıkış akımı ön
panelden ya da tarayıcıdan ayarlanır.

![Ön panel: OUT1 40 MHz](docs/img/panel-view-a.svg)

- GPS / PLL kilidi LED'lerde, kayıp sayacı web'de
- OUT1 (A) / OUT2 (b) frekansı: panelden 1 Hz adımla ayar, web'den doğrudan
- İki frekans birlikte üretilemiyorsa diğer çıkış için **en yakın frekansı önerir**
- Çift tıkla aynı frekansı iki çıkışa birden yazma
- Çıkış akımı 8 / 16 / 24 / 32 mA
- Resmi Windows programının (GPSClockConfig V9.12) işlevlerine sahip web arayüzü
- Wi-Fi: kayıtlı ağa bağlanır, olmazsa kendi erişim noktasını (`TA-GPS`) açar
- Web'den firmware güncelleme

Geliştirme durumu ve kaldığımız yer: [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md).

## Hikâye

Elimde uzun zamandır "içine bir şeyler yaparım" dediğim VICTOR marka bir
frekansmetre vardı. Bir yanda da her zaman bir Windows bilgisayara ihtiyaç
duyan Leo Bodnar GPSDO. GPSDO'yu aldığımdan beri pek kullanamamıştım; her
seferinde bilgisayar bulmak ve programlamak zor geliyordu.

Bu yüzden VICTOR kutusunun içine bir Raspberry Pi Pico W ile birlikte bir
yerleşim yaptım. Böylece bütün ayarları kutunun tuşları ve eklediğim döner
encoder ile yapabiliyorum.

Orijinal frekansmetrenin üstünde 7-segment bir gösterge, arkasında da
ZLG7289A kontrolcüsü vardı. O mimariyi bozmamak için LCD yerine 7-segment
göstergeyi kullanmaya devam ettim. Biraz da nostalji olsun diye.

Açık kaynak kodlu bir proje buldum:
[hamarituc/lbgpsdo](https://github.com/hamarituc/lbgpsdo). Ondan yola çıkarak
ve Windows yazılımının haberleşmesini dinleyerek (sniff) Leo Bodnar'ın
haberleşme mantığını çıkardım. Sonunda web arayüzünden kontrol ve firmware
güncelleme gibi pek çok özelliği oldu.

## Fotoğraflar

![VICTOR kutusunun içi: frekansmetre kartı, Pico W'lu ön panel ve Leo Bodnar GPSDO](docs/photos/inside-overview.jpeg)

<table>
<tr>
<td width="33%"><img src="docs/photos/case-open.jpeg" alt="Açık kutu"><br>VICTOR kutusu açık: frekansmetrenin kendi kartı ve ön panel</td>
<td width="33%"><img src="docs/photos/case-pinout-notes.jpeg" alt="Bağlantı notları"><br>Panel konnektörünün bacak bağlantılarını çıkarırken</td>
<td width="33%"><img src="docs/photos/panel-back.jpeg" alt="Panelin arkası"><br>Panelin arkası: ZLG7289A ve yassı kablo</td>
</tr>
<tr>
<td><img src="docs/photos/panel-arduino-test.jpeg" alt="Tezgâhta panel"><br>Panelin tezgâhta Arduino UNO ile ilk denemeleri</td>
<td><img src="docs/photos/panel-power.jpeg" alt="Panel beslemesi"><br>Panelin 5 V besleme konnektörü</td>
<td><img src="docs/photos/oled-prototype.jpeg" alt="OLED denemesi"><br>7-segment'te kalmadan önce OLED ekran ve encoder ile breadboard denemesi</td>
</tr>
</table>

[![Video: panelin ilk denemesi](docs/photos/panel-first-test.jpg)](docs/photos/panel-first-test.mp4)

Video ([panel-first-test.mp4](docs/photos/panel-first-test.mp4)): panelin ilk
denemesi, açılış yazısı kayarak geçiyor.

## İçindekiler

1. [Donanım ve bağlantılar](#donanım-ve-bağlantılar)
2. [Açılış](#açılış)
3. [Ön panel kullanımı](#ön-panel-kullanımı)
4. [Wi-Fi](#wi-fi)
5. [Web arayüzü](#web-arayüzü)
6. [Web'den firmware güncelleme](#webden-firmware-güncelleme)
7. [Derleme](#derleme)
8. [Dosyalar](#dosyalar)

## Donanım ve bağlantılar

| Parça | Not |
|---|---|
| Raspberry Pi **Pico W** (RP2040 + CYW43) | Wi-Fi PIO0'ı kullanır, USB host PIO1'de |
| ZLG7289A / HD7279A paneli | 8 haneli 7-segment + tuşlar, 5 V ile beslenir; 3.3 V Pico ile arasında seviye dönüştürücü var |
| EC-11 döner encoder | butonu panelin tuş matrisine bağlı |
| 4 durum LED'i | her biri Pico'nun bir pinine (eski transistör devre dışı) |
| Dişi USB-A konnektör | GPSDO buraya takılır |

### USB host portu (Pico-PIO-USB)

Pico'nun kendi micro-USB'si programlama / seri log için boş kalır. GPSDO, iki
GPIO üzerinden yazılımla oluşturulan ikinci USB portuna bağlanır:

| USB-A | Pico |
|---|---|
| VBUS (5V) | VBUS (pin 40) |
| D+ | GP0 (pin 1) |
| D- | GP1 (pin 2) |
| GND | GND (pin 3) |

İstersen D+ / D- hatlarına seri 22 Ω direnç koy. GPSDO beslemesi Pico'nun
micro-USB'sinden geçer: en az 500 mA verebilen bir adaptör kullan.

### Panel, encoder, LED'ler

| Sinyal | Pico |
|---|---|
| ZLG7289A CLK | GP2 (pin 4) |
| ZLG7289A DIO | GP3 (pin 5) |
| ZLG7289A KEY | GP4 (pin 6) |
| ZLG7289A CS | GP5 (pin 7) |
| Encoder A | GP6 (pin 9) |
| Encoder B | GP7 (pin 10) |
| Encoder ortak uç | GND |
| LED1 (GPS kilidi) | GP8 (pin 11) |
| LED2 (PLL kilidi) | GP9 (pin 12) |
| LED3 (güç) | GP10 (pin 14) |
| LED5 (Wi-Fi) | GP11 (pin 15) |

LED'ler aktif düşük: anotlar ortak +, katotlar ~550 Ω üzerinden pinlere.
Encoder butonu ZLG7289A tuş matrisindedir (kod `06`).
Bütün pinler `platformio.ini` içindeki `-DPIN_*` ayarlarıdır.

## Açılış

1. 4 LED ve bütün segmentler 3 kez yanıp söner, sonra çevrede dönen bir
   ışık demosu.
2. `OH2UDS/TA7W GPSDO` yazısı soldan sağa kayar.

   ![Açılış yazısı](docs/img/panel-boot.svg)
3. Wi-Fi: kayıtlı ağa bağlanmayı dener (`COnnECt`, en çok 20 sn).
   - Bağlanırsa aldığı IP adresi kayarak yazılır.
   - Bağlanamazsa `TA-GPS` erişim noktasını açar, `AP MODE` yazar.

     ![AP MODE](docs/img/panel-ap-mode.svg)
4. Herhangi bir tuşa basınca normal çalışmaya geçer.

## Ön panel kullanımı

### Tuşlar

| Tuş (ZLG kodu) | Normal mod | Frekans ayarı | Akım ayarı |
|---|---|---|---|
| 1. tuş (`05`) | A/b: haneler sola geri kayar | bir hane sola | – |
| 2. tuş (`07`) | – | iptal (yazmadan çık) | iptal |
| 3. tuş (`02`) | A/b: gizli 10 Hz / 1 Hz hanelerini gösterir | bir hane sağa | – |
| 4. tuş (`04`) | A ↔ b | – | – |
| Encoder butonu (`06`) | ayara gir (çift tık: iki çıkış birden) | hesapla ve yaz | yaz |
| Encoder çevirme | sayfa: A → b → IP → Akım → A … | yanıp sönen haneyi değiştir | 8/16/24/32 mA |

### LED'ler

| LED | Anlamı |
|---|---|
| LED1 | GPS kilidi: kilitliyse sabit, değilse hızlı yanıp söner |
| LED2 | PLL kilidi: kilitliyse sabit, değilse hızlı yanıp söner |
| LED3 | Güç: her zaman yanar |
| LED5 | Wi-Fi: ağa bağlıysa sabit, erişim noktası (`TA-GPS`) modunda yavaş yanıp söner (1 Hz), ağ yoksa sönük |

GPSDO takılı değilken LED1 ve LED2 hızlı yanıp söner.

### Sayfalar

| Görünüm | Anlamı |
|---|---|
| ![A](docs/img/panel-view-a.svg) | OUT1 (A), MHz, 100 Hz çözünürlük. Harften sonraki nokta çıkışın açık olduğunu gösterir: PLL kilitliyse sabit, değilse yanıp söner |
| ![b](docs/img/panel-view-b.svg) | OUT2 (b) |
| ![IP](docs/img/panel-view-ip.svg) | IP adresi, kayarak (`IP …` ağa bağlı, `AP …` erişim noktası, `nO nEt` bağlantı yok) |
| ![Akım](docs/img/panel-view-level.svg) | Çıkış akımı |
| ![nO USb](docs/img/panel-no-usb.svg) | GPSDO takılı değil |

Çıkış kapalıysa `A    OFF` görünür.

### Frekans ayarı

A ya da b sayfasında encoder butonuna (`06`) bas:

![Ayar modu](docs/img/panel-edit.svg)

- Yanıp sönen hane değiştirilen hanedir (yukarıda turuncu). `02` sağa, `05`
  sola gider; encoder haneyi artırır / azaltır (eldeli).
- Ayar 1 Hz'e kadar iner. Ekranda 7 hane görünür: en sağ haneden sonra sağa
  gidince sayı bir hane sola kayar, sola dönünce gizlenen haneler geri gelir.

  ![Kayan haneler](docs/img/panel-edit-scroll.svg)
- `07` ayardan yazmadan çıkar.
- Tekrar `06`: PLL bölücüleri hesaplanır ve yazılır, diğer çıkış frekansını
  korur. Başarılıysa bütün noktalar 3 kez yanıp söner:

  ![Yazıldı](docs/img/panel-done.svg)

**Diğer çıkış korunamıyorsa** (iki çıkış ortak N1_HS bölücüsünü paylaşır,
ör. 40 MHz + 144 MHz olmaz): ayarlanan çıkış tam değerinde tutulur, diğer
çıkışın alabileceği **en yakın frekans** onun harfiyle 5 saniye yanıp söner:

![Öneri](docs/img/panel-suggest.svg)

- Yanıp sönerken `06`: iki çıkış birlikte yazılır.
- `07` (iptal): öneri sessizce bırakılır, hiçbir şey değişmez.
- 5 sn geçerse ya da başka tuşa basılırsa: hiçbir şey değişmez, `Err`.

  ![Err](docs/img/panel-err.svg)

**Çift tık:** ayara `06`'ya hızlı iki kez basarak girersen harf A / b arasında
değişir; ayarlanan frekans iki çıkışa birden yazılır.

![Çift tık](docs/img/panel-edit-both.svg)

Tek başına bile üretilemeyen frekanslarda (ör. 123,4567 MHz) `Err` görünür.

### Akım ayarı

Akım sayfasında `06`: değer yanıp söner, encoder 8 / 16 / 24 / 32 mA seçer,
`06` yazar, `07` yazmadan çıkar.

![Akım ayarı](docs/img/panel-level-edit.svg)

## Wi-Fi

| Durum | Ne olur | Adres |
|---|---|---|
| Kayıtlı ağ var, bağlandı | İstemci modu, IP panelde kayar | DHCP'den gelen adres |
| Kayıtlı ağ yok / bağlanamadı | Erişim noktası `TA-GPS`, şifre `TA-GPS12` | `http://192.168.4.1` |

Her açılışta kayıtlı ağ yeniden denenir. Adres her zaman panelin IP
sayfasından okunabilir.

**Ağ tanımlama:** `TA-GPS` ağına bağlan, `http://192.168.4.1/wifi` adresini
aç. Sayfa çevredeki ağları sinyal gücüyle listeler (**Yeniden tara** ile
güncellenir). Ağa tıkla, şifreyi yaz, **Kaydet ve yeniden başlat**. Cihaz o ağa
bağlanır. **Kayıtlı ağı sil** cihazı yine erişim noktası moduna döndürür.
Aynı sayfa cihaz ağa bağlıyken kendi adresinde de açılır.

![Wi-Fi sayfası](docs/img/web-wifi.png)

Ağ bilgisi flash'ta (EEPROM emülasyonu) durur, firmware güncellemesinde
silinmez.

## Web arayüzü

Cihazın adresini tarayıcıda aç. Resmi Windows programının işlevleri:

![Web arayüzü](docs/img/web-main.png)

- **Durum:** GPS / PLL kilidi, kayıp sayacı (saniyede bir güncellenir)
- **Çıkışlar:** OUT1 / OUT2 frekansı, aç/kapat, **Port Led Blink** (çıkışın LED'ini
  yakıp söndürür), çıkış seviyesi 8/16/24/32 mA
- **Frekans planlayıcı:** GPS referansı + iki hedef frekans → **Hesapla (Calculate)**
  PLL bölücülerini hesaplar (cihaza yazmaz)
- **PLL ayarları:** N3, N2_HS, N2_LS, N1_HS, NC1_LS, NC2_LS, BW, SKEW;
  F3 / Fosc / çıkışlar ve sınır kontrolü yazarken hesaplanır
- **Uygula (cihaza yaz)** / **Cihazdan oku**
- **Firmware:** çalışan sürüm (derleme zamanı) ve güncelleme sayfasına bağlantı

Resmi programdaki "Sleep" yok (komut kodu bilinmiyor).

JSON API (aynı sayfanın kullandığı):

| İstek | İş |
|---|---|
| `GET /api/status` | durum, ayarlar, plan, firmware sürümü |
| `POST /api/check` | verilen bölücülerin planı ve sınır kontrolü |
| `POST /api/find` | `fin`, `f1`, `f2` → bölücüler |
| `POST /api/apply` | ayarları cihaza yaz |
| `POST /api/identify` | çıkış LED'ini yakıp söndür (bit 0/1, 0 = dur) |

## Web'den firmware güncelleme

USB kablosu gerekmeden yeni firmware yüklenir.

**Tarayıcıdan:**

1. Derle: `pio run -e picow` → `.pio/build/picow/firmware.bin`
2. `http://<cihaz>/update` aç (web arayüzünün altındaki **Firmware güncelle**).
3. `firmware.bin` dosyasını seç (UF2 değil; `.bin.gz` de olur), **Yükle ve
   yeniden başlat**. İlerleme çubuğu dolar, "Update Success! Rebooting..."
   gelir.
4. Cihaz yeniden başlar (açılış gösterisi). Web sayfasındaki **Pico
   firmware** satırı yeni derleme zamanını göstermeli.

![Firmware güncelleme](docs/img/web-update.png)

**Komut satırından:**

```sh
pio run -e picow
curl -F "firmware=@.pio/build/picow/firmware.bin;filename=firmware.bin" http://<cihaz>/update
curl -s http://<cihaz>/api/status | grep -o '"fw":"[^"]*"'   # yeni sürüm mü?
```

`<cihaz>`: istemci modunda panelin IP sayfasındaki adres, erişim noktası
modunda `192.168.4.1`.

Nasıl çalışır: imaj önce flash'taki 1 MB'lık LittleFS alanına yazılır,
yeniden başlarken eskisinin üzerine kopyalanır (`board_build.filesystem_size
= 1m`). Bu sırada gücü kesme. Her derleme `tools/fw_version.py` ile derleme
zamanını firmware'e yazar, böylece hangi sürümün çalıştığı görülür.

Dikkat:

- Güncellemeden sonra cihaz Wi-Fi'ye yeniden bağlanırken kayıtlı ağa
  bağlanamayıp `TA-GPS` erişim noktası moduna düşebilir. Cihazı bulamazsan
  hem ev ağındaki adresine hem `TA-GPS` ağına bak (bkz.
  [DEVELOPMENT.md](docs/DEVELOPMENT.md)).
- Açılışta tuş beklenirken de web çalışır; güncelleme için panele dokunmak
  gerekmez.
- `/update` şifresizdir: ağdaki herkes firmware yükleyebilir.
- Web'den yükleme bozulursa: BOOTSEL'e basılı tutup Pico'yu USB'ye tak,
  `pio run -e picow -t upload`.

## Derleme

```sh
pio run -e picow                 # derle
pio run -e picow -t upload       # USB ile yükle (BOOTSEL)
pio device monitor -b 115200     # seri log
tools/host_test.sh               # PLL hesabının PC'de testi
python3 tools/panel_svg.py       # docs/img/panel-*.svg resimlerini yeniden üret
```

arduino-pico (earlephilhower) çekirdeği, Pico-PIO-USB ve Adafruit TinyUSB
host. CPU 120 MHz (PIO-USB 12 MHz'in katı ister).

## Dosyalar

- `lib/gpsdo/` – protokol ve PLL hesabı (`find`, `find_near`, `plan`,
  `validate`); donanımdan bağımsız, PC'de test edilir
- `src/link.cpp` – USB host (çekirdek 1), GPSDO ile konuşma
- `src/console.cpp` – ön panel davranışı: sayfalar, ayar modları, LED'ler
- `src/panel.cpp` – ZLG7289A 7-segment + tuş sürücüsü
- `src/encoder.cpp`, `src/leds.cpp`, `src/keys.h` – encoder, LED'ler, tuş kodları
- `src/net.cpp` – Wi-Fi (istemci / erişim noktası) ve `/wifi` sayfası
- `src/web.cpp` – web arayüzü (`/`), JSON API, `/update`
- `src/main.cpp` – açılış akışı
- `test/host_test.cpp` – PLL hesabı testleri
- `tools/fw_version.py` – derleme zamanını firmware'e yazar
- `tools/panel_svg.py` – dokümandaki panel resimleri
- `tools/gpsdo_probe.py` – Linux'ta GPSDO'yu okuyan teşhis aracı
- `tools/zlg7289/` – panelin ilk testleri (Arduino Uno)

## Kaynaklar

- GPSDO protokolü: [hamarituc/lbgpsdo](https://github.com/hamarituc/lbgpsdo)
- Gösterge / tuş kontrolcüsü veri sayfası: [docs/ZLG7289B.pdf](docs/ZLG7289B.pdf)
  (ZLG7289B, üreticinin Çince veri sayfası; komutlar ve SPI zamanlaması
  burada kullanılan ZLG7289A ile aynı)
