// Which ZLG7289 outputs drive the panel's discrete LEDs?
// Phase 1 (6 s): chip TEST command 0xBF, every one of the 64 segment outputs on.
//   If an LED stays dark here, it is NOT driven by the ZLG7289.
// Phase 2: one segment at a time, 1.2 s each: digit 1 (leftmost) .. 8, segments
//   A B C D E F G DP. The lit 7-seg segment itself shows the position; any LED
//   that lights together with it shares that digit/segment line. Logged on serial.
// The display is rewritten every 30 ms (it is only stable with periodic refresh).
// Then it repeats.
#include <Arduino.h>

const uint8_t PIN_CS = 7, PIN_CLK = 8, PIN_DIO = 9;
const unsigned long TEST_MS = 6000, STEP_MS = 1200, FRAME_MS = 30;
static const char SEGNAME[8][3] = {"A", "B", "C", "D", "E", "F", "G", "DP"};
static const uint8_t SEGBIT[8] = {0x40, 0x20, 0x10, 0x08, 0x04, 0x02, 0x01, 0x80};

static void writeByte(uint8_t b) {
  for (uint8_t i = 0; i < 8; i++, b <<= 1) {
    digitalWrite(PIN_DIO, (b & 0x80) ? HIGH : LOW);
    digitalWrite(PIN_CLK, HIGH); delayMicroseconds(10);
    digitalWrite(PIN_CLK, LOW);  delayMicroseconds(10);
  }
  digitalWrite(PIN_DIO, LOW);
}

static void cmd(uint8_t c) {
  digitalWrite(PIN_CS, LOW); delayMicroseconds(50);
  writeByte(c);
  digitalWrite(PIN_CS, HIGH); delayMicroseconds(50);
}

static void cmdData(uint8_t c, uint8_t d) {
  digitalWrite(PIN_CS, LOW); delayMicroseconds(50);
  writeByte(c);
  delayMicroseconds(30);
  writeByte(d);
  digitalWrite(PIN_CS, HIGH); delayMicroseconds(50);
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_CS, OUTPUT);  digitalWrite(PIN_CS, HIGH);
  pinMode(PIN_CLK, OUTPUT); digitalWrite(PIN_CLK, LOW);
  pinMode(PIN_DIO, OUTPUT); digitalWrite(PIN_DIO, LOW);
  delay(200);
  Serial.println(F("LED scan: 6 s all-on test, then one segment at a time"));
}

void loop() {
  static unsigned long cycleStart = millis(), lastFrame = 0;
  static int8_t lastStep = -2;
  unsigned long now = millis();
  if (now - lastFrame < FRAME_MS) return;
  lastFrame = now;

  unsigned long t = now - cycleStart;
  if (t < TEST_MS) {
    if (lastStep != -1) { Serial.println(F("TEST: all 64 outputs on")); lastStep = -1; }
    cmd(0xBF);
    return;
  }
  uint8_t step = (t - TEST_MS) / STEP_MS;
  if (step >= 64) {
    cycleStart = now;
    cmd(0xA4);
    Serial.println(F("--- repeat ---"));
    return;
  }
  uint8_t pos = step / 8, seg = step % 8;  // pos 0 = leftmost
  if (step != lastStep) {
    if (lastStep == -1) { cmd(0xA4); delay(5); }  // leave test mode
    lastStep = step;
    Serial.print(F("digit ")); Serial.print(pos + 1); Serial.print(F(" (from left) seg "));
    Serial.println(SEGNAME[seg]);
  }
  cmdData(0x88, 0xFF);
  cmdData(0x98, 0xFF);
  for (uint8_t i = 0; i < 8; i++) cmdData(0x90 + (7 - i), i == pos ? SEGBIT[seg] : 0);
}
