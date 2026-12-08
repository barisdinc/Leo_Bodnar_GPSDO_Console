// ZLG7289A key codes of this panel (read with the key learn mode, 2026-12-07).
#pragma once
#include <stdint.h>

constexpr uint8_t KEY_1 = 0x05;    // panel keys, in order
constexpr uint8_t KEY_2 = 0x07;
constexpr uint8_t KEY_3 = 0x02;
constexpr uint8_t KEY_4 = 0x04;
constexpr uint8_t KEY_ENC = 0x06;  // encoder push switch

// What the keys do (src/console.cpp).
constexpr uint8_t KEY_LEFT = KEY_1;    // 05: edit, one digit left
constexpr uint8_t KEY_CANCEL = KEY_2;  // 07: leave any edit without writing
constexpr uint8_t KEY_RIGHT = KEY_3;   // 02: edit, one digit right
constexpr uint8_t KEY_AB = KEY_4;      // 04: view, A <-> b
