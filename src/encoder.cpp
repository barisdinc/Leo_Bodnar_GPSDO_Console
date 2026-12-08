#include "encoder.h"

#include <Arduino.h>

#ifndef PIN_ENC_A
#define PIN_ENC_A 6
#endif
#ifndef PIN_ENC_B
#define PIN_ENC_B 7
#endif
// Quadrature steps per detent: 4 for the usual EC-11 (one full cycle per
// click). Use 2 if every click counts as half a step.
#ifndef ENC_STEPS_PER_DETENT
#define ENC_STEPS_PER_DETENT 4
#endif
// Set to 1 if UP and DOWN come out swapped.
#ifndef ENC_REVERSE
#define ENC_REVERSE 0
#endif

namespace {

// Index: previous AB state << 2 | new AB state. Valid single-step moves give
// +1/-1; no change and impossible jumps (contact bounce) give 0, so bounce
// back and forth cancels itself out.
constexpr int8_t STEP[16] = {0, -1, 1, 0, 1, 0, 0, -1, -1, 0, 0, 1, 0, 1, -1, 0};

volatile uint8_t state = 0;
volatile int32_t steps = 0;  // quarter steps not yet turned into detents

uint8_t read_ab() { return (digitalRead(PIN_ENC_A) ? 2 : 0) | (digitalRead(PIN_ENC_B) ? 1 : 0); }

void on_change() {
  uint8_t s = read_ab();
  steps += STEP[(state << 2) | s];
  state = s;
}

}  // namespace

void encoder_init() {
  pinMode(PIN_ENC_A, INPUT_PULLUP);
  pinMode(PIN_ENC_B, INPUT_PULLUP);
  state = read_ab();
  attachInterrupt(digitalPinToInterrupt(PIN_ENC_A), on_change, CHANGE);
  attachInterrupt(digitalPinToInterrupt(PIN_ENC_B), on_change, CHANGE);
}

int32_t encoder_take() {
  noInterrupts();
  int32_t detents = steps / ENC_STEPS_PER_DETENT;  // keeps the partial step
  steps -= detents * ENC_STEPS_PER_DETENT;
  interrupts();
  return ENC_REVERSE ? -detents : detents;
}
