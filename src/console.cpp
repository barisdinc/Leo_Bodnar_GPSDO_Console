// Front panel behaviour.
//
// View mode:   the encoder steps through the pages
//                "A 40.0000" = OUT1 in MHz, "b140.0000" = OUT2,
//                "IP 192.168.1.20" (scrolling) = Wi-Fi address,
//                "I 16 mA" = output drive level (KEY_ENC: encoder picks
//                8/16/24/32 mA, the number blinks, KEY_ENC writes it).
//              A decimal point after the letter means the output is on:
//              steady when the PLL is locked, blinking when it is not.
//              KEY_RIGHT (02) / KEY_LEFT (05) slide the A/b digits to show
//              the hidden 10 Hz and 1 Hz digits (as in edit mode).
//              KEY_AB (04) switches A <-> b. KEY_ENC starts editing the shown output.
// Edit mode:   the selected digit blinks. KEY_RIGHT (02) moves right, KEY_LEFT
//              (05) moves left, the encoder changes the digit (with carry). Editing
//              goes down to 1 Hz: past the last shown digit the number
//              shifts left, and moving back left brings the hidden digits back.
//              Entering with a double click of KEY_ENC edits both outputs
//              (the letter alternates A / b) and writes the value to both.
//              KEY_ENC computes the PLL plan and writes it; the other output
//              keeps its frequency.
// KEY_CANCEL (07) leaves any edit (frequency, current, offer) without writing.
// If the other output cannot keep its frequency (both share N1_HS), the
// nearest frequency it can have is offered instead: the other output's letter
// and that frequency blink for 5 s. KEY_ENC meanwhile writes both; KEY_CANCEL
// drops it quietly; otherwise (time out or any other key) nothing changes and
// "Err" is shown.
// After a successful write every decimal point blinks 3 times; on failure
// "Err" is shown briefly. Either way the panel goes back to view mode.
//
// Layout (8 digits): [letter][100 MHz][10 MHz][1 MHz].[100 kHz][10 kHz][1 kHz][100 Hz]
#include "console.h"

#include <Arduino.h>
#include <stdio.h>
#include <string.h>

#include "encoder.h"
#include "keys.h"
#include "leds.h"
#include "link.h"
#include "net.h"
#include "panel.h"

namespace {

enum Mode { VIEW, EDIT, LEVEL_EDIT, SUGGEST, WRITING, DONE, ERROR_MSG };

constexpr uint8_t CELLS = 8;
// Editing works on 9 digits (100 MHz .. 1 Hz); the panel shows 7 of them
// after the letter, so the window scrolls when the cursor leaves it.
constexpr uint8_t EDIT_DIGITS = 9, WINDOW = CELLS - 1, MHZ_DIGIT = 2;
constexpr uint32_t STEP_HZ[EDIT_DIGITS] = {100000000, 10000000, 1000000, 100000, 10000,
                                           1000,      100,      10,      1};
constexpr uint32_t BLINK_MS = 250;
constexpr uint32_t WRITE_TIMEOUT_MS = 5000;
constexpr uint32_t SUGGEST_MS = 5000;      // how long the offered frequency blinks
constexpr uint32_t DOUBLE_CLICK_MS = 400;  // 2nd KEY_ENC this soon after entering edit = both

Mode mode = VIEW;
enum Page : uint8_t { PAGE_A, PAGE_B, PAGE_IP, PAGE_LEVEL, PAGE_COUNT };
uint8_t page = PAGE_A;
bool chan_b = false;   // false = OUT1 (A), true = OUT2 (b); follows `page`
uint32_t edit_hz = 0;  // value being edited
uint8_t cursor = MHZ_DIGIT;  // edited digit, 0 = 100 MHz .. 8 = 1 Hz
uint8_t win = 0;
uint8_t view_win = 0;  // view window of the A/b pages, moved with KEY_LEFT / KEY_RIGHT
bool edit_both = false;
uint8_t edit_level = 0;  // 0..3 = 8/16/24/32 mA  // double click: the value goes to OUT1 and OUT2             // first digit shown (0..EDIT_DIGITS - WINDOW)
uint32_t mode_ms = 0;
uint32_t edit_start_ms = 0;  // when edit mode was entered (double click detection)  // when the current mode started
uint32_t write_seq = 0;
gpsdo::Config suggest_cfg;  // plan with the offered frequency of the other output
uint32_t suggest_hz = 0;
char shown[32] = "\x01";  // last text sent to the panel

uint32_t round_hz(double f) { return (uint32_t)(f + 0.5); }

uint32_t output_hz(const DevState& d, bool b) {
  gpsdo::Plan p = gpsdo::plan(d.cfg);
  return round_hz(b ? p.fout2 : p.fout1);
}

// Fills the 8 cell characters for `hz`; leading zeros of the MHz part are
// blank (the 1 MHz digit always shows).
void digits_of(uint32_t hz, char cells[CELLS], bool b = chan_b) {
  uint32_t units = (hz + 50) / 100;  // 100 Hz units
  uint32_t mhz = units / 10000, frac = units % 10000;
  char tmp[16];
  snprintf(tmp, sizeof(tmp), "%3lu%04lu", (unsigned long)(mhz % 1000), (unsigned long)frac);
  cells[0] = b ? 'b' : 'A';  // a 7-segment "B" would look like an 8
  memcpy(cells + 1, tmp, 7);
}

// All 9 digits of `hz` (100 MHz .. 1 Hz); MHz leading zeros are blank (the
// 1 MHz digit always shows).
void nine_digits(uint32_t hz, char dig[EDIT_DIGITS + 1]) {
  snprintf(dig, EDIT_DIGITS + 1, "%3lu%06lu", (unsigned long)(hz / 1000000 % 1000),
           (unsigned long)(hz % 1000000));
}

// Panel text: `letter`, optional point after it, then the 7 digits from
// `first` on with the point after the 1 MHz digit.
void window_text(char letter, bool letter_dot, const char* dig, uint8_t first, char* out) {
  *out++ = letter;
  if (letter_dot) *out++ = '.';
  for (uint8_t i = first; i < first + WINDOW; i++) {
    *out++ = dig[i];
    if (i == MHZ_DIGIT) *out++ = '.';
  }
  *out = 0;
}

// Text for panel_text(): the cells with a decimal point after the 1 MHz digit,
// or after every cell if `all_dots`.
void compose(const char cells[CELLS], bool all_dots, char* out) {
  for (uint8_t i = 0; i < CELLS; i++) {
    *out++ = cells[i];
    if (all_dots || i == 3) *out++ = '.';
  }
  *out = 0;
}

void show(const char* text) {
  if (strcmp(text, shown) != 0) {
    panel_text(text);
    strncpy(shown, text, sizeof(shown) - 1);
  }
}

// Like show(), but text longer than 8 digits scrolls.
void show_scroll(const char* text) {
  if (strcmp(text, shown) != 0) {
    panel_scroll(text);
    strncpy(shown, text, sizeof(shown) - 1);
  }
}

void ip_page() {
  char text[32];
  if (!net_connected())
    snprintf(text, sizeof(text), "nO nEt");
  else if (net_mode() == NET_AP)
    snprintf(text, sizeof(text), "AP %s", net_ip().toString().c_str());
  else
    snprintf(text, sizeof(text), "IP %s", net_ip().toString().c_str());
  show_scroll(text);
}

void set_mode(Mode m) {
  mode = m;
  mode_ms = millis();
}

// ---- LEDs ----
// LED1 = GPS (SAT) lock, LED2 = PLL lock: steady when locked, fast blinking
// when not (also while the GPSDO is missing).
// LED3 = power, always on. LED5 = Wi-Fi: steady when joined to a network,
// slow blink (1 Hz) in access point mode, off when there is no network.
void status_leds(const DevState& d) {
  bool blink_on = (millis() / 100) % 2;  // 5 Hz
  bool have = d.connected && d.have_status;
  led_set(0, have && d.st.sat_lock ? true : blink_on);
  led_set(1, have && d.st.pll_lock ? true : blink_on);
  bool slow_on = (millis() / 500) % 2;  // 1 Hz
  bool net = net_connected();
  led_set(2, true);
  led_set(3, net && (net_mode() == NET_STA || slow_on));
}

// ---- modes ----

// "I 16 mA": output drive level; the number is blank when !lit.
void level_text(uint8_t level, bool lit, char* out) {
  if (lit)
    sprintf(out, "I %2d mA", gpsdo::level_ma(level));
  else
    strcpy(out, "I    mA");
}

// Drive level page in edit: the encoder picks 8/16/24/32 mA, KEY_ENC writes.
void level_edit(const DevState& d, uint8_t key) {
  if (!d.connected || !d.have_cfg || key == KEY_CANCEL) {
    set_mode(VIEW);
    return;
  }
  int32_t turns = encoder_take();
  if (turns) {
    int v = edit_level + turns;
    edit_level = (uint8_t)(v < 0 ? 0 : v > 3 ? 3 : v);
    mode_ms = millis();
  }
  if (key == KEY_ENC) {
    gpsdo::Config cfg = d.cfg;
    cfg.level = edit_level;
    Request r{};
    r.type = REQ_WRITE_CONFIG;
    r.cfg = cfg;
    write_seq = d.cfg_seq;
    if (!link_post(r)) {
      set_mode(ERROR_MSG);
      return;
    }
    Serial.printf("set: level %d mA\n", gpsdo::level_ma(edit_level));
    set_mode(WRITING);
    return;
  }
  char text[16];
  level_text(edit_level, ((millis() - mode_ms) / BLINK_MS) % 2 == 0, text);
  show(text);
}

void view(const DevState& d, uint8_t key) {
  char text[32];
  int32_t turns = encoder_take();
  if (turns) page = (uint8_t)(((int)page + turns % PAGE_COUNT + PAGE_COUNT) % PAGE_COUNT);
  if (key == KEY_AB) page = page == PAGE_A ? PAGE_B : PAGE_A;
  // KEY_RIGHT / KEY_LEFT slide the A/b window over the hidden 10 Hz and 1 Hz
  // digits, as in edit mode.
  if (key == KEY_RIGHT && view_win < EDIT_DIGITS - WINDOW) view_win++;
  if (key == KEY_LEFT && view_win > 0) view_win--;
  if (page == PAGE_IP) {
    ip_page();
    return;
  }
  chan_b = page == PAGE_B;
  if (!d.connected) {
    show("nO USb");
    return;
  }
  if (!d.have_cfg) {
    show(page == PAGE_LEVEL ? "I  --" : chan_b ? "b   ----" : "A   ----");
    return;
  }
  if (page == PAGE_LEVEL) {
    if (key == KEY_ENC) {
      edit_level = d.cfg.level & 3;
      set_mode(LEVEL_EDIT);
      return;
    }
    level_text(d.cfg.level, true, text);
    show(text);
    return;
  }
  bool on = chan_b ? d.cfg.out2 : d.cfg.out1;
  if (key == KEY_ENC) {
    edit_hz = output_hz(d, chan_b);
    cursor = MHZ_DIGIT;
    win = view_win;  // editing starts with the window being shown
    edit_both = false;
    set_mode(EDIT);
    edit_start_ms = millis();
    return;
  }
  if (!on) {
    show(chan_b ? "b    OFF" : "A    OFF");
    return;
  }
  // The output is on: a decimal point after the letter, steady while the PLL
  // is locked, blinking while it is not.
  bool locked = d.have_status && d.st.pll_lock;
  char dig[EDIT_DIGITS + 1];
  nine_digits(output_hz(d, chan_b), dig);
  window_text(chan_b ? 'b' : 'A', locked || (millis() / BLINK_MS) % 2 == 0, dig, view_win, text);
  show(text);
}

// Sends `cfg` to the GPSDO and waits for the result in WRITING.
void post_write(const DevState& d, const gpsdo::Config& cfg) {
  Request r{};
  r.type = REQ_WRITE_CONFIG;
  r.cfg = cfg;
  write_seq = d.cfg_seq;
  if (!link_post(r)) {
    set_mode(ERROR_MSG);
    return;
  }
  gpsdo::Plan p = gpsdo::plan(cfg);
  Serial.printf("set: OUT1 %lu Hz, OUT2 %lu Hz\n", (unsigned long)round_hz(p.fout1),
                (unsigned long)round_hz(p.fout2));
  set_mode(WRITING);
}

void start_write(const DevState& d) {
  if (edit_both) {
    gpsdo::Config cfg = d.cfg;
    if (!gpsdo::find(d.cfg.fin, edit_hz, edit_hz, cfg)) {
      Serial.printf("set: no PLL plan for %lu Hz\n", (unsigned long)edit_hz);
      set_mode(ERROR_MSG);
      return;
    }
    post_write(d, cfg);
    return;
  }
  uint32_t other = output_hz(d, !chan_b);
  uint32_t f1 = chan_b ? other : edit_hz, f2 = chan_b ? edit_hz : other;
  gpsdo::Config cfg = d.cfg;
  if (gpsdo::find(d.cfg.fin, f1, f2, cfg)) {
    post_write(d, cfg);
    return;
  }
  // Keep the edited output exact, find the nearest frequency for the other one.
  show("CALC");
  double near = 0;
  suggest_cfg = d.cfg;
  if (!gpsdo::find_near(d.cfg.fin, chan_b ? 2 : 1, edit_hz, other, suggest_cfg, near)) {
    Serial.printf("set: no PLL plan for %lu Hz\n", (unsigned long)edit_hz);
    set_mode(ERROR_MSG);
    return;
  }
  suggest_hz = round_hz(near);
  Serial.printf("set: OUT1 %lu Hz + OUT2 %lu Hz impossible; offering %s %lu Hz\n",
                (unsigned long)f1, (unsigned long)f2, chan_b ? "OUT1" : "OUT2",
                (unsigned long)suggest_hz);
  encoder_take();
  set_mode(SUGGEST);
}

// The other output's offered frequency blinks; KEY_ENC accepts it.
void suggest(const DevState& d, uint8_t key) {
  if (key == KEY_ENC && d.connected && d.have_cfg) {
    post_write(d, suggest_cfg);
    return;
  }
  if (key == KEY_CANCEL) {
    Serial.println("set: offer cancelled");
    set_mode(VIEW);
    return;
  }
  if (key != PANEL_NO_KEY || !d.connected || millis() - mode_ms > SUGGEST_MS) {
    Serial.println("set: offer not taken, nothing changed");
    set_mode(ERROR_MSG);
    return;
  }
  char cells[CELLS], text[32];
  digits_of(suggest_hz, cells, !chan_b);
  bool lit = ((millis() - mode_ms) / BLINK_MS) % 2 == 0;
  if (lit)
    compose(cells, false, text);
  else
    text[0] = 0;
  show(text);
}

void edit(const DevState& d, uint8_t key) {
  if (!d.connected || !d.have_cfg) {
    set_mode(VIEW);
    return;
  }
  if (key == KEY_CANCEL) {
    set_mode(VIEW);
    return;
  }
  if (key == KEY_RIGHT && cursor < EDIT_DIGITS - 1) cursor++;
  if (key == KEY_LEFT && cursor > 0) cursor--;
  if (cursor < win) win = cursor;                            // reveal the digit on the left
  if (cursor >= win + WINDOW) win = cursor - WINDOW + 1;     // shift to the right
  if (key == KEY_RIGHT || key == KEY_LEFT) mode_ms = millis();      // show the new digit at once
  int32_t turns = encoder_take();
  if (turns) {
    int64_t v = (int64_t)edit_hz + (int64_t)turns * STEP_HZ[cursor];
    if (v < gpsdo::FOUT_MIN) v = gpsdo::FOUT_MIN;
    if (v > gpsdo::FOUT_MAX) v = gpsdo::FOUT_MAX;
    edit_hz = (uint32_t)v;
    mode_ms = millis();  // restart the blink so the new digit is visible
  }
  if (key == KEY_ENC) {
    if (!edit_both && millis() - edit_start_ms < DOUBLE_CLICK_MS) {
      edit_both = true;  // double click: edit both outputs
      return;
    }
    start_write(d);
    return;
  }
  char dig[EDIT_DIGITS + 1];
  nine_digits(edit_hz, dig);
  bool lit = ((millis() - mode_ms) / BLINK_MS) % 2 == 0;
  if (!lit)
    dig[cursor] = ' ';
  else if (dig[cursor] == ' ')
    dig[cursor] = '0';  // a blank leading digit shows 0 while selected
  char text[32];
  // Editing both outputs: the letter alternates A / b.
  window_text(edit_both ? ((millis() / 500) % 2 ? 'b' : 'A') : (chan_b ? 'b' : 'A'), false, dig, win, text);
  show(text);
}

void writing(const DevState& d) {
  if (d.cfg_seq != write_seq) {  // the link re-reads the config after writing
    set_mode(d.last_write_ok ? DONE : ERROR_MSG);
    if (!d.last_write_ok) Serial.println("set: write failed");
  } else if (millis() - mode_ms > WRITE_TIMEOUT_MS) {
    Serial.println("set: no answer from the GPSDO");
    set_mode(ERROR_MSG);
  }
}

// Every decimal point blinks 3 times over the new frequency.
void done(const DevState& d) {
  uint32_t t = millis() - mode_ms;
  if (t >= 6 * BLINK_MS) {
    set_mode(VIEW);
    return;
  }
  char cells[CELLS], text[32];
  bool dots = (t / BLINK_MS) % 2 == 0;
  if (page == PAGE_LEVEL) {
    level_text(d.cfg.level, true, text);
    if (dots) strcat(text, ".");
    show(text);
    return;
  }
  digits_of(d.have_cfg ? output_hz(d, chan_b) : edit_hz, cells);
  compose(cells, dots, text);
  show(text);
}

void error_msg() {
  show("Err");
  if (millis() - mode_ms > 1500) set_mode(VIEW);
}

}  // namespace

void console_loop() {
  DevState d = link_snapshot();
  uint8_t key = panel_poll_key();
  status_leds(d);
  switch (mode) {
    case VIEW: view(d, key); break;
    case EDIT: edit(d, key); break;
    case LEVEL_EDIT: level_edit(d, key); break;
    case SUGGEST: suggest(d, key); break;
    case WRITING: writing(d); break;
    case DONE: done(d); break;
    case ERROR_MSG: error_msg(); break;
  }
  if (mode != EDIT && mode != LEVEL_EDIT && mode != VIEW) encoder_take();  // ignore turns meanwhile
}
