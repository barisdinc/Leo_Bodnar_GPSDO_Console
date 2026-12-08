// ZLG7289A driver, ported from tools/zlg7289 (validated there on an Uno).
#include "panel.h"

#include <Arduino.h>
#include <string.h>

#ifndef PIN_ZLG_CS
#define PIN_ZLG_CS 5
#endif
#ifndef PIN_ZLG_CLK
#define PIN_ZLG_CLK 2
#endif
#ifndef PIN_ZLG_DIO
#define PIN_ZLG_DIO 3
#endif
#ifndef PIN_ZLG_KEY
#define PIN_ZLG_KEY 4  // low while a key is held
#endif

namespace {

constexpr uint8_t CMD_RESET = 0xA4;
constexpr uint8_t CMD_RAW = 0x90;  // + digit: segments as given, no decoding
constexpr uint8_t CMD_BLINK = 0x88;
constexpr uint8_t CMD_BLANK = 0x98;
constexpr uint8_t CMD_READKEY = 0x15;

// Raw segment bits: DP A B C D E F G (bit 7 ... bit 0)
constexpr uint8_t SEG_DP = 0x80;

// Only digits that change are written: rewriting a digit with the same
// content makes it flicker. If the display blanks when left idle (seen on the
// Uno test), set this to e.g. 1000 to rewrite every digit that often anyway.
// 0 = never.
#ifndef PANEL_KEEPALIVE_MS
#define PANEL_KEEPALIVE_MS 0
#endif
constexpr uint32_t KEEPALIVE_MS = PANEL_KEEPALIVE_MS;
constexpr uint32_t SCROLL_MS = 350;
constexpr size_t MAX_CELLS = 48;

uint8_t cells[MAX_CELLS];  // rendered text, one byte per digit
size_t n_cells = 0;
bool scrolling = false;
size_t scroll_pos = 0;
uint32_t last_refresh = 0, last_scroll = 0;
uint8_t shown[8];  // what each digit shows now, 0 = leftmost
bool key_down = false;

void t_cs() { delayMicroseconds(50); }
void t_bit() { delayMicroseconds(10); }
void t_byte() { delayMicroseconds(30); }

void write_byte(uint8_t b) {
  pinMode(PIN_ZLG_DIO, OUTPUT);
  for (uint8_t i = 0; i < 8; i++) {  // MSB first
    digitalWrite(PIN_ZLG_DIO, (b & 0x80) ? HIGH : LOW);
    digitalWrite(PIN_ZLG_CLK, HIGH);
    t_bit();
    digitalWrite(PIN_ZLG_CLK, LOW);
    t_bit();
    b <<= 1;
  }
  digitalWrite(PIN_ZLG_DIO, LOW);
}

uint8_t read_byte() {
  pinMode(PIN_ZLG_DIO, INPUT_PULLUP);
  uint8_t b = 0;
  for (uint8_t i = 0; i < 8; i++) {
    digitalWrite(PIN_ZLG_CLK, HIGH);
    t_bit();
    b = (b << 1) | (digitalRead(PIN_ZLG_DIO) ? 1 : 0);
    digitalWrite(PIN_ZLG_CLK, LOW);
    t_bit();
  }
  pinMode(PIN_ZLG_DIO, OUTPUT);
  return b;
}

void cmd(uint8_t c) {
  digitalWrite(PIN_ZLG_CS, LOW);
  t_cs();
  write_byte(c);
  digitalWrite(PIN_ZLG_CS, HIGH);
}

void cmd_data(uint8_t c, uint8_t d) {
  digitalWrite(PIN_ZLG_CS, LOW);
  t_cs();
  write_byte(c);
  t_byte();
  write_byte(d);
  digitalWrite(PIN_ZLG_CS, HIGH);
}

uint8_t glyph(char ch) {
  switch (ch) {
    case '0': case 'O': return 0x7E;
    case '1': return 0x30;
    case '2': return 0x6D;
    case '3': return 0x79;
    case '4': return 0x33;
    case '5': case 'S': case 's': return 0x5B;
    case '6': return 0x5F;
    case '7': return 0x70;
    case '8': return 0x7F;
    case '9': return 0x7B;
    case 'A': case 'a': return 0x77;
    case 'b': case 'B': return 0x1F;
    case 'C': return 0x4E;
    case 'c': return 0x0D;
    case 'd': case 'D': return 0x3D;
    case 'E': case 'e': return 0x4F;
    case 'F': case 'f': return 0x47;
    case 'G': case 'g': return 0x5E;
    case 'H': return 0x37;
    case 'h': return 0x17;
    case 'I': return 0x06;
    case 'i': return 0x10;
    case 'J': case 'j': return 0x3C;
    case 'L': case 'l': return 0x0E;
    case 'n': case 'N': return 0x15;
    case 'o': return 0x1D;
    case 'P': case 'p': return 0x67;
    case 'r': case 'R': return 0x05;
    case 't': case 'T': return 0x0F;
    case 'U': return 0x3E;
    case 'u': return 0x1C;
    case 'y': case 'Y': return 0x3B;
    case '-': return 0x01;
    case '_': return 0x08;
    case '/': return 0x25;  // B + G + E: a slash from top right to bottom left
    default: return 0x00;
  }
}

void render(const char* s) {
  n_cells = 0;
  for (; *s && n_cells < MAX_CELLS; s++) {
    if (*s == '.') {
      if (n_cells == 0) cells[n_cells++] = 0;
      cells[n_cells - 1] |= SEG_DP;
    } else if (*s == 'M' || *s == 'm') {
      // Two digits: a "∩" followed by a "‾|" reads as an M.
      cells[n_cells++] = 0x76;
      if (n_cells < MAX_CELLS) cells[n_cells++] = 0x70;
    } else if (*s == 'W' || *s == 'w') {
      // Two digits: a "U" followed by a "_|" reads as a W.
      cells[n_cells++] = 0x3E;
      if (n_cells < MAX_CELLS) cells[n_cells++] = 0x18;
    } else {
      cells[n_cells++] = glyph(*s);
    }
  }
}

// Segments for physical position p (0 = leftmost).
uint8_t at(size_t p) {
  if (!scrolling) return p < n_cells ? cells[p] : 0;
  // Text enters from the right, followed by a 4-digit gap. Only text longer
  // than 8 digits scrolls, so period > 8.
  size_t period = n_cells + 4;
  size_t i = (scroll_pos + p + period - 8) % period;
  return i < n_cells ? cells[i] : 0;
}

// Writes the digits whose content changed; all of them if `all`.
void refresh(bool all = false) {
  for (uint8_t p = 0; p < 8; p++) {
    uint8_t v = at(p);
    if (all || v != shown[p]) {
      cmd_data(CMD_RAW + (7 - p), v);  // digit 0 is the rightmost one
      shown[p] = v;
    }
  }
}

}  // namespace

void panel_init() {
  pinMode(PIN_ZLG_CS, OUTPUT);
  digitalWrite(PIN_ZLG_CS, HIGH);
  pinMode(PIN_ZLG_CLK, OUTPUT);
  digitalWrite(PIN_ZLG_CLK, LOW);
  pinMode(PIN_ZLG_DIO, OUTPUT);
  digitalWrite(PIN_ZLG_DIO, LOW);
  pinMode(PIN_ZLG_KEY, INPUT_PULLUP);
  delay(50);  // the chip's own power-on reset
  cmd(CMD_RESET);
  delay(5);
  cmd_data(CMD_BLINK, 0xFF);  // no digit blinks
  cmd_data(CMD_BLANK, 0xFF);  // all digits visible
  n_cells = 0;
  scrolling = false;
  refresh(true);
  last_refresh = millis();
  // A key held at power-up must not count as the first press.
  key_down = digitalRead(PIN_ZLG_KEY) == LOW;
}

void panel_text(const char* s) {
  render(s);
  scrolling = false;
  refresh();
}

void panel_raw(const uint8_t raw[8]) {
  memcpy(cells, raw, 8);
  n_cells = 8;
  scrolling = false;
  refresh();
}

void panel_scroll_once(const char* s, uint32_t step_ms) {
  render(s);
  uint8_t text[MAX_CELLS];
  size_t n = n_cells;
  memcpy(text, cells, n);
  // Window start k: from "first character on the rightmost digit" to
  // "last character gone off the left".
  for (int k = -7; k <= (int)n; k++) {
    uint8_t win[8];
    for (int p = 0; p < 8; p++) {
      int i = k + p;
      win[p] = (i >= 0 && i < (int)n) ? text[i] : 0;
    }
    panel_raw(win);
    delay(step_ms);
  }
}

void panel_scroll(const char* s) {
  render(s);
  scrolling = n_cells > 8;
  scroll_pos = 0;
  last_scroll = millis();
  refresh();
}

void panel_tick() {
  uint32_t now = millis();
  if (scrolling && now - last_scroll >= SCROLL_MS) {
    last_scroll = now;
    scroll_pos = (scroll_pos + 1) % (n_cells + 4);
    refresh();
  }
  if (KEEPALIVE_MS && now - last_refresh >= KEEPALIVE_MS) {
    refresh(true);
    last_refresh = now;
  }
}

bool panel_key_held() { return digitalRead(PIN_ZLG_KEY) == LOW; }

uint8_t panel_poll_key() {
  if (digitalRead(PIN_ZLG_KEY) == HIGH) {
    key_down = false;
    return PANEL_NO_KEY;
  }
  if (key_down) return PANEL_NO_KEY;
  digitalWrite(PIN_ZLG_CS, LOW);
  t_cs();
  write_byte(CMD_READKEY);
  t_byte();
  uint8_t k = read_byte();
  digitalWrite(PIN_ZLG_CS, HIGH);
  if (k == PANEL_NO_KEY) return PANEL_NO_KEY;  // KEY line glitch, try again
  key_down = true;
  return k;
}
