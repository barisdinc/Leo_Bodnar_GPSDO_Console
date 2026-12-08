// GPSDO Console - Raspberry Pi Pico W
//   core 0: Wi-Fi, 7-segment + key panel
//   core 1: USB host (Pico-PIO-USB) talking to the Leo Bodnar GPS Reference Clock
#include <Arduino.h>
#include <string.h>

#include "console.h"
#include "link.h"
#include "net.h"
#include "encoder.h"
#include "leds.h"
#include "panel.h"
#include "web.h"

// GPSDO state on the USB serial port: once a second while it changes, and a
// reminder every 10 s.
static void report_gpsdo() {
  static uint32_t last = 0, last_print = 0;
  static char prev[192] = "";
  if (millis() - last < 1000) return;
  last = millis();
  DevState d = link_snapshot();
  char line[192];
  if (!d.connected) {
    snprintf(line, sizeof(line), "GPSDO: not connected");
  } else {
    int n = snprintf(line, sizeof(line), "GPSDO: connected");
    if (d.have_status)
      n += snprintf(line + n, sizeof(line) - n, ", SAT %s, PLL %s, loss %u, flags %02X%s",
                    d.st.sat_lock ? "lock" : "NO lock", d.st.pll_lock ? "lock" : "NO lock",
                    d.st.loss_count, d.st.raw_flags, d.polled_status ? " (polled)" : "");
    else
      n += snprintf(line + n, sizeof(line) - n, ", no status yet");
    if (d.have_cfg) {
      gpsdo::Plan p = gpsdo::plan(d.cfg);
      // printf here has no %f: print Hz with 3 decimals from integers.
      auto hz = [](double f, unsigned long& whole, unsigned& milli) {
        uint64_t m = (uint64_t)(f * 1000.0 + 0.5);
        whole = (unsigned long)(m / 1000);
        milli = (unsigned)(m % 1000);
      };
      unsigned long w1, w2;
      unsigned m1, m2;
      hz(p.fout1, w1, m1);
      hz(p.fout2, w2, m2);
      snprintf(line + n, sizeof(line) - n,
               ", OUT1 %s %lu.%03u Hz, OUT2 %s %lu.%03u Hz, %d mA, fin %lu Hz",
               d.cfg.out1 ? "on" : "off", w1, m1, d.cfg.out2 ? "on" : "off", w2, m2,
               gpsdo::level_ma(d.cfg.level), (unsigned long)d.cfg.fin);
    } else {
      snprintf(line + n, sizeof(line) - n, ", no config yet");
    }
  }
#if GPSDO_DEBUG  // interrupt report rate and GET_REPORT fallback counters
  static uint32_t prev_rep = 0, prev_unl = 0, last_stats = 0;
  if (d.connected && millis() - last_stats >= 10000) {
    last_stats = millis();
    Serial.printf("  last 10 s: %lu reports, %lu with PLL unlocked (total %lu) | GET_REPORT ok %lu fail %lu, bytes %02X %02X %02X %02X\n",
                  (unsigned long)(d.reports - prev_rep),
                  (unsigned long)(d.pll_unlock_reports - prev_unl), (unsigned long)d.reports,
                  (unsigned long)d.polls_ok, (unsigned long)d.polls_fail, d.poll_bytes[0],
                  d.poll_bytes[1], d.poll_bytes[2], d.poll_bytes[3]);
    prev_rep = d.reports;
    prev_unl = d.pll_unlock_reports;
  }
#endif
  if (strcmp(line, prev) != 0 || millis() - last_print >= 10000) {
    Serial.println(line);
    strcpy(prev, line);
    last_print = millis();
  }
}

// Power-up show: all LEDs and every display segment blink together 3 times,
// then a segment runs once around the edge of the display with a short tail
// while the LEDs chase along.
static void boot_demo() {
  uint8_t cells[8];
  for (int i = 0; i < 3; i++) {
    memset(cells, 0xFF, sizeof(cells));
    panel_raw(cells);
    for (uint8_t l = 0; l < LED_COUNT; l++) led_set(l, true);
    delay(250);
    memset(cells, 0, sizeof(cells));
    panel_raw(cells);
    for (uint8_t l = 0; l < LED_COUNT; l++) led_set(l, false);
    delay(250);
  }

  // Edge of the display as (digit, segment) steps, clockwise from top left.
  struct Step {
    uint8_t digit, seg;
  };
  Step path[20];
  int n = 0;
  for (uint8_t p = 0; p < 8; p++) path[n++] = {p, 0x40};  // top, left to right
  path[n++] = {7, 0x20};                                   // right side, down
  path[n++] = {7, 0x10};
  for (int p = 7; p >= 0; p--) path[n++] = {(uint8_t)p, 0x08};  // bottom, right to left
  path[n++] = {0, 0x04};                                         // left side, up
  path[n++] = {0, 0x02};
  constexpr int TAIL = 4;
  for (int head = 0; head < n + TAIL; head++) {
    memset(cells, 0, sizeof(cells));
    for (int t = 0; t < TAIL; t++) {
      int i = head - t;
      if (i >= 0 && i < n) cells[path[i].digit] |= path[i].seg;
    }
    panel_raw(cells);
    for (uint8_t l = 0; l < LED_COUNT; l++) led_set(l, l == (head / 3) % LED_COUNT);
    delay(60);
  }
  memset(cells, 0, sizeof(cells));
  panel_raw(cells);
  for (uint8_t l = 0; l < LED_COUNT; l++) led_set(l, false);
}

// Boot: join the saved network (or open the TA-GPS access point), show the IP
// address or "AP MODE" on the panel, and wait for any key.
static void boot_network() {
  panel_init();
  boot_demo();
  panel_scroll_once("OH2UDS/TA7W GPSDO", 250);
  net_start();
  web_setup();
  if (net_mode() == NET_STA)
    panel_scroll(net_ip().toString().c_str());
  else
    panel_text("AP MODE");
  while (panel_poll_key() == PANEL_NO_KEY) {
    panel_tick();
    net_loop();  // the setup page already works while waiting
    report_gpsdo();
    delay(5);
  }
  panel_text("");
}

void setup() {
  Serial.begin(115200);
  // Give a serial monitor up to 2 s to attach so the boot messages are seen.
  for (uint32_t t0 = millis(); !Serial && millis() - t0 < 2000;) delay(10);
  leds_init();
  link_init();
  boot_network();
  encoder_init();
}

void loop() {
  net_loop();
  report_gpsdo();
  console_loop();
  panel_tick();
  delay(5);
}

void setup1() {
  // PIO-USB needs a system clock that is a multiple of 12 MHz (120 or 240 MHz).
  while (F_CPU % 12000000 != 0) delay(1000);
  link_usb_setup();
}

void loop1() { link_usb_loop(); }
