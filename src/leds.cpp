#include "leds.h"

#include <Arduino.h>

#ifndef PIN_LED1
#define PIN_LED1 8
#endif
#ifndef PIN_LED2
#define PIN_LED2 9
#endif
#ifndef PIN_LED3
#define PIN_LED3 10
#endif
#ifndef PIN_LED5
#define PIN_LED5 11
#endif

namespace {
constexpr uint8_t PINS[LED_COUNT] = {PIN_LED1, PIN_LED2, PIN_LED3, PIN_LED5};
}

void leds_init() {
  for (uint8_t p : PINS) {
    digitalWrite(p, HIGH);  // off before the pin starts driving
    pinMode(p, OUTPUT);
  }
}

void led_set(uint8_t index, bool on) {
  if (index < LED_COUNT) digitalWrite(PINS[index], on ? LOW : HIGH);
}
