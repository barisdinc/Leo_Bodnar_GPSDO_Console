# GPSDO Console

**English** | [Türkçe](README.tr.md)

A standalone front panel for the Leo Bodnar **GPS Reference Clock** (USB
`1dd2:2210`, two-output model), built from a Raspberry Pi Pico W, a ZLG7289A
7-segment/key panel, an EC-11 rotary encoder and Wi-Fi. No computer needed:
frequencies and output drive are set from the front panel or a web browser.

![Front panel: OUT1 40 MHz](docs/img/panel-view-a.en.svg)

- GPS / PLL lock on LEDs, loss counter on the web page
- OUT1 (A) / OUT2 (b) frequency: 1 Hz steps on the panel, direct entry on the web
- When two frequencies can't be produced together, it **offers the nearest
  frequency** for the other output
- Double click writes the same frequency to both outputs
- Output drive 8 / 16 / 24 / 32 mA
- Web UI with the features of the official Windows tool (GPSClockConfig V9.12)
- Wi-Fi: joins the saved network, otherwise opens its own access point (`TA-GPS`)
- Firmware update over the web

Development status and where we left off: [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md)
(in Turkish).

## Story

For a long time I had a VICTOR frequency counter that I kept saying I would
build something into one day. On the other side there was the Leo Bodnar
GPSDO, which always needs a Windows computer. Since I bought the GPSDO I had
hardly used it: finding a computer and programming it every time felt like too
much work.

So I fitted a Raspberry Pi Pico W inside the VICTOR case. Now I can make every
setting with the case's keys and a rotary encoder I added.

The original counter had a 7-segment display on top, driven by a ZLG7289A
controller behind it. To keep that architecture I stayed with the 7-segment
display instead of an LCD. And a bit for nostalgia, too.

I found an open source project,
[hamarituc/lbgpsdo](https://github.com/hamarituc/lbgpsdo). Starting from it,
and by sniffing the communication of the Windows software, I worked out how
the Leo Bodnar talks over USB. In the end it gained many features, like
control and firmware update from a web interface.

## Photos

![Inside the VICTOR case: counter board, front panel with the Pico W, and the Leo Bodnar GPSDO](docs/photos/inside-overview.jpeg)

<table>
<tr>
<td width="33%"><img src="docs/photos/case-open.jpeg" alt="Case open"><br>The VICTOR case open: the counter's own board and the front panel</td>
<td width="33%"><img src="docs/photos/case-pinout-notes.jpeg" alt="Pinout notes"><br>Working out the panel connector pinout</td>
<td width="33%"><img src="docs/photos/panel-back.jpeg" alt="Panel back"><br>Back of the panel: ZLG7289A and the ribbon cable</td>
</tr>
<tr>
<td><img src="docs/photos/panel-arduino-test.jpeg" alt="Panel on the bench"><br>First tests of the panel on the bench, driven from an Arduino UNO</td>
<td><img src="docs/photos/panel-power.jpeg" alt="Panel power"><br>The panel's 5 V supply connector</td>
<td><img src="docs/photos/oled-prototype.jpeg" alt="OLED prototype"><br>Breadboard try with an OLED screen and encoder, before staying with the 7-segment display</td>
</tr>
</table>

[![Video: first panel test](docs/photos/panel-first-test.jpg)](docs/photos/panel-first-test.mp4)

Video ([panel-first-test.mp4](docs/photos/panel-first-test.mp4)): the panel's
first test, with the boot text scrolling past.

## Contents

1. [Hardware and wiring](#hardware-and-wiring)
2. [Boot](#boot)
3. [Using the front panel](#using-the-front-panel)
4. [Wi-Fi](#wi-fi)
5. [Web interface](#web-interface)
6. [Firmware update over the web](#firmware-update-over-the-web)
7. [Building](#building)
8. [Files](#files)

## Hardware and wiring

| Part | Note |
|---|---|
| Raspberry Pi **Pico W** (RP2040 + CYW43) | Wi-Fi uses PIO0, the USB host runs on PIO1 |
| ZLG7289A / HD7279A panel | 8-digit 7-segment + keys, 5 V supply; a level shifter sits between it and the 3.3 V Pico |
| EC-11 rotary encoder | its push switch is in the panel's key matrix |
| 4 status LEDs | each on its own Pico pin (the old driver transistor is bypassed) |
| Female USB-A connector | the GPSDO plugs in here |

### USB host port (Pico-PIO-USB)

The Pico's own micro-USB stays free for programming and the serial log. The
GPSDO plugs into a second USB port made in software on two GPIOs:

| USB-A | Pico |
|---|---|
| VBUS (5V) | VBUS (pin 40) |
| D+ | GP0 (pin 1) |
| D- | GP1 (pin 2) |
| GND | GND (pin 3) |

Optionally put 22 Ω series resistors in D+ / D-. The GPSDO is powered through
the Pico's micro-USB: use a supply that gives at least 500 mA.

### Panel, encoder, LEDs

| Signal | Pico |
|---|---|
| ZLG7289A CLK | GP2 (pin 4) |
| ZLG7289A DIO | GP3 (pin 5) |
| ZLG7289A KEY | GP4 (pin 6) |
| ZLG7289A CS | GP5 (pin 7) |
| Encoder A | GP6 (pin 9) |
| Encoder B | GP7 (pin 10) |
| Encoder common | GND |
| LED1 (GPS lock) | GP8 (pin 11) |
| LED2 (PLL lock) | GP9 (pin 12) |
| LED3 (power) | GP10 (pin 14) |
| LED5 (Wi-Fi) | GP11 (pin 15) |

The LEDs are active low: common anode, cathodes to the pins through ~550 Ω.
The encoder switch sits in the ZLG7289A key matrix (code `06`).
All pins are the `-DPIN_*` settings in `platformio.ini`.

## Boot

1. All 4 LEDs and every segment blink 3 times, then a light runs around the
   display.
2. `OH2UDS/TA7W GPSDO` scrolls past.

   ![Boot text](docs/img/panel-boot.en.svg)
3. Wi-Fi: it tries the saved network (`COnnECt`, up to 20 s).
   - If it joins, the IP address it got scrolls past.
   - If not, it opens the `TA-GPS` access point and shows `AP MODE`.

     ![AP MODE](docs/img/panel-ap-mode.en.svg)
4. Any key continues to normal operation.

## Using the front panel

### Keys

| Key (ZLG code) | Normal | Frequency edit | Current edit |
|---|---|---|---|
| 1st key (`05`) | A/b: digits slide back left | one digit left | – |
| 2nd key (`07`) | – | cancel (leave without writing) | cancel |
| 3rd key (`02`) | A/b: show the hidden 10 Hz / 1 Hz digits | one digit right | – |
| 4th key (`04`) | A ↔ b | – | – |
| Encoder push (`06`) | start editing (double click: both outputs) | compute and write | write |
| Encoder turn | page: A → b → IP → current → A … | change the blinking digit | 8/16/24/32 mA |

### LEDs

| LED | Meaning |
|---|---|
| LED1 | GPS lock: steady when locked, fast blink when not |
| LED2 | PLL lock: steady when locked, fast blink when not |
| LED3 | Power: always on |
| LED5 | Wi-Fi: steady when joined to a network, slow blink (1 Hz) in access point (`TA-GPS`) mode, off with no network |

While no GPSDO is plugged in, LED1 and LED2 blink fast.

### Pages

| Display | Meaning |
|---|---|
| ![A](docs/img/panel-view-a.en.svg) | OUT1 (A), MHz, 100 Hz resolution. The point after the letter means the output is on: steady when the PLL is locked, blinking when not |
| ![b](docs/img/panel-view-b.en.svg) | OUT2 (b) |
| ![IP](docs/img/panel-view-ip.en.svg) | IP address, scrolling (`IP …` joined, `AP …` access point, `nO nEt` no network) |
| ![Current](docs/img/panel-view-level.en.svg) | Output drive current |
| ![nO USb](docs/img/panel-no-usb.en.svg) | GPSDO not plugged in |

A disabled output shows `A    OFF`.

### Setting a frequency

On the A or b page press the encoder (`06`):

![Edit mode](docs/img/panel-edit.en.svg)

- The blinking digit is the one being changed (orange above). `02` moves
  right, `05` left; the encoder steps the digit up / down (with carry).
- Editing goes down to 1 Hz. The display shows 7 digits: moving right past
  the last one shifts the number one digit left, and moving back left brings
  the hidden digits back.

  ![Scrolling digits](docs/img/panel-edit-scroll.en.svg)
- `07` leaves editing without writing.
- `06` again: the PLL dividers are computed and written, and the other output
  keeps its frequency. On success every decimal point blinks 3 times:

  ![Written](docs/img/panel-done.en.svg)

**If the other output can't keep its frequency** (both outputs share the N1_HS
divider, e.g. 40 MHz + 144 MHz is impossible): the edited output is kept
exact, and the **nearest frequency** the other output can have blinks with
its letter for 5 seconds:

![Offer](docs/img/panel-suggest.en.svg)

- `06` while it blinks: both outputs are written.
- `07` (cancel): the offer is dropped quietly, nothing changes.
- After 5 s, or on any other key: nothing changes, `Err` is shown.

  ![Err](docs/img/panel-err.en.svg)

**Double click:** enter editing with a quick double press of `06`; the letter
alternates A / b and the value is written to both outputs.

![Double click](docs/img/panel-edit-both.en.svg)

Frequencies that can't be produced even on their own (e.g. 123.4567 MHz)
give `Err`.

### Setting the output current

On the current page press `06`: the value blinks, the encoder picks 8 / 16 /
24 / 32 mA, `06` writes it, `07` leaves without writing.

![Current edit](docs/img/panel-level-edit.en.svg)

## Wi-Fi

| Situation | What happens | Address |
|---|---|---|
| Saved network, joined | Client mode, IP scrolls on the panel | from DHCP |
| No saved network / can't join | Access point `TA-GPS`, password `TA-GPS12` | `http://192.168.4.1` |

The saved network is tried again at every boot. The address can always be
read on the panel's IP page.

**Setting up the network:** join the `TA-GPS` network and open
`http://192.168.4.1/wifi`. The page lists nearby networks by signal strength
(**Yeniden tara** = rescan). Click a network, enter the password, press
**Kaydet ve yeniden başlat** (save and restart). The device then joins that
network. **Kayıtlı ağı sil** (forget) puts it back into access point mode.
The same page is also served on the device's address while it is joined.

![Wi-Fi page](docs/img/web-wifi.png)

The network settings live in flash (EEPROM emulation) and survive firmware
updates. The web pages are in Turkish.

## Web interface

Open the device's address in a browser. It has the official Windows tool's
features:

![Web interface](docs/img/web-main.png)

- **Durum (status):** GPS / PLL lock, loss counter (updated every second)
- **Çıkışlar (outputs):** OUT1 / OUT2 frequency, enable, **Port Led Blink**
  (identify: blinks the output's LED), output drive 8/16/24/32 mA
- **Frekans planlayıcı (planner):** GPS reference + two target frequencies →
  **Hesapla (Calculate)** computes the PLL dividers (does not write)
- **PLL ayarları (PLL settings):** N3, N2_HS, N2_LS, N1_HS, NC1_LS, NC2_LS,
  BW, SKEW; F3 / Fosc / outputs and limit checks update while typing
- **Uygula** (apply, write to the device) / **Cihazdan oku** (read back)
- **Firmware:** running version (build time) and a link to the update page

The official tool's "Sleep" is missing (its command code is unknown).

JSON API (used by the page itself):

| Request | Does |
|---|---|
| `GET /api/status` | status, settings, plan, firmware version |
| `POST /api/check` | plan and limit check of the given dividers |
| `POST /api/find` | `fin`, `f1`, `f2` → dividers |
| `POST /api/apply` | write the settings to the device |
| `POST /api/identify` | blink an output's LED (bits 0/1, 0 = stop) |

## Firmware update over the web

New firmware can be loaded without a USB cable.

**From the browser:**

1. Build: `pio run -e picow` → `.pio/build/picow/firmware.bin`
2. Open `http://<device>/update` (**Firmware güncelle** at the bottom of the
   web UI).
3. Choose `firmware.bin` (not the UF2; `.bin.gz` also works) and press
   **Yükle ve yeniden başlat** (upload and restart). The progress bar fills
   and "Update Success! Rebooting..." appears.
4. The device restarts (boot show). The **Pico firmware** line on the web page
   should show the new build time.

![Firmware update](docs/img/web-update.png)

**From the command line:**

```sh
pio run -e picow
curl -F "firmware=@.pio/build/picow/firmware.bin;filename=firmware.bin" http://<device>/update
curl -s http://<device>/api/status | grep -o '"fw":"[^"]*"'   # new version?
```

`<device>`: the address on the panel's IP page in client mode, `192.168.4.1`
in access point mode.

How it works: the image is first written to the 1 MB LittleFS area in flash
and copied over the old one on reboot (`board_build.filesystem_size = 1m`).
Don't cut the power meanwhile. Every build stamps its build time into the
firmware (`tools/fw_version.py`), so you can see which version runs.

Notes:

- After an update the device may fail to rejoin the saved network and fall
  back to the `TA-GPS` access point. If you can't find it, look both at its
  address on your network and on `TA-GPS` (LED5 tells which: steady = your
  network, blinking = `TA-GPS`).
- The web server already runs while the boot screen waits for a key; no need
  to touch the panel for an update.
- `/update` has no password: anyone on the network can load firmware.
- If a web update goes wrong: hold BOOTSEL, plug the Pico into USB,
  `pio run -e picow -t upload`.

## Building

```sh
pio run -e picow                 # build
pio run -e picow -t upload       # upload over USB (BOOTSEL)
pio device monitor -b 115200     # serial log
tools/host_test.sh               # PLL math tests on the PC
python3 tools/panel_svg.py       # regenerate docs/img/panel-*.svg
```

arduino-pico (earlephilhower) core, Pico-PIO-USB and the Adafruit TinyUSB
host. CPU at 120 MHz (PIO-USB needs a multiple of 12 MHz).

## Files

- `lib/gpsdo/` – protocol and PLL math (`find`, `find_near`, `plan`,
  `validate`); hardware independent, tested on the PC
- `src/link.cpp` – USB host (core 1), talking to the GPSDO
- `src/console.cpp` – front panel behaviour: pages, edit modes, LEDs
- `src/panel.cpp` – ZLG7289A 7-segment + key driver
- `src/encoder.cpp`, `src/leds.cpp`, `src/keys.h` – encoder, LEDs, key codes
- `src/net.cpp` – Wi-Fi (client / access point) and the `/wifi` page
- `src/web.cpp` – web UI (`/`), JSON API, `/update`
- `src/main.cpp` – boot sequence
- `test/host_test.cpp` – PLL math tests
- `tools/fw_version.py` – stamps the build time into the firmware
- `tools/panel_svg.py` – the panel pictures in these docs
- `tools/gpsdo_probe.py` – diagnostic tool that reads the GPSDO on Linux
- `tools/zlg7289/` – first panel tests (Arduino Uno)

## References

- GPSDO protocol: [hamarituc/lbgpsdo](https://github.com/hamarituc/lbgpsdo)
- Display / key controller datasheet: [docs/ZLG7289B.pdf](docs/ZLG7289B.pdf)
  (ZLG7289B, manufacturer's datasheet in Chinese; commands and SPI timing are
  the same as the ZLG7289A used here)
