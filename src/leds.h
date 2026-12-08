// Panel status LEDs: common anode on 3V3, each cathode (via 550 ohm) on its own
// GPIO, so a LOW pin lights the LED. LED4 and LED6 are not connected.
#pragma once
#include <stdint.h>

constexpr uint8_t LED_COUNT = 4;  // index 0..3 = LED1, LED2, LED3, LED5

void leds_init();  // all off
void led_set(uint8_t index, bool on);
