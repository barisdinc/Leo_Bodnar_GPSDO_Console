// EC-11 rotary encoder on two GPIOs (A, B; common to GND), read by interrupts.
// Its push switch is wired into the ZLG7289A key matrix, not here.
#pragma once
#include <stdint.h>

void encoder_init();
// Detents turned since the last call: > 0 clockwise (UP), < 0 counter-clockwise.
int32_t encoder_take();
