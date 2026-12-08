// ZLG7289A / HD7279A 8-digit 7-segment + key panel (bit-banged, core 0 only).
#pragma once
#include <stdint.h>

constexpr uint8_t PANEL_NO_KEY = 0xFF;

void panel_init();
// Shows text left-aligned. '.' lights the decimal point of the previous
// character, 'M' and 'W' take two digits. Unknown characters are blank.
void panel_text(const char* s);
// Scrolls text right to left, repeating, when it does not fit in 8 digits.
void panel_scroll(const char* s);
// Scrolls text once across the display, from the right edge until it has
// left on the left; blocks meanwhile.
void panel_scroll_once(const char* s, uint32_t step_ms);
// Shows raw segment bytes, cells[0] = leftmost digit.
// Bits: 0x80 DP, 0x40 A (top), 0x20 B, 0x10 C, 0x08 D (bottom), 0x04 E, 0x02 F, 0x01 G (middle).
void panel_raw(const uint8_t cells[8]);
// Call often: advances scrolling text and, if PANEL_KEEPALIVE_MS is set,
// rewrites every digit that often.
void panel_tick();
// Key code of a new key press, or PANEL_NO_KEY. Holding a key reports it once.
uint8_t panel_poll_key();
// True while any panel key is held down (the KEY line is low).
bool panel_key_held();
