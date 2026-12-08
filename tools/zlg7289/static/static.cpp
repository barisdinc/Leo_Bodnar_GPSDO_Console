// Build env "scope" adds -DREPEAT_MS=50: same content rewritten every 50 ms for the scope.
// ZLG7289A static test: writes "12345678" ONCE at power-up, then never touches the bus again.
// CS stays HIGH, CLK and DIO stay LOW. No serial input, no key reading, no refresh.
// If the display still changes after the "written" message, something other than
// this Uno is driving the chip (or the chip is resetting/misbehaving on its own).
#include <Arduino.h>

const uint8_t PIN_CS = 7, PIN_CLK = 8, PIN_DIO = 9;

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

static void writeAll() {
  cmdData(0x88, 0xFF);  // no blinking
  cmdData(0x98, 0xFF);  // all digits on
  uint32_t n = 12345678;  // digit 0 = rightmost
  for (uint8_t d = 0; d < 8; d++, n /= 10) cmdData(0x80 + d, n % 10);
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_CS, OUTPUT);  digitalWrite(PIN_CS, HIGH);
  pinMode(PIN_CLK, OUTPUT); digitalWrite(PIN_CLK, LOW);
  pinMode(PIN_DIO, OUTPUT); digitalWrite(PIN_DIO, LOW);
  delay(200);
  cmd(0xA4);            // reset
  delay(5);
  writeAll();
  Serial.println(F("written 12345678 once; bus is now idle forever"));
}

void loop() {
#ifdef REPEAT_MS
  // Scope build: rewrite the same content every REPEAT_MS so CS/CLK/DIO show bursts.
  static unsigned long w = 0;
  if (millis() - w >= REPEAT_MS) { w = millis(); writeAll(); }
#endif
  static unsigned long t = 0;
  if (millis() - t >= 5000) {  // heartbeat only, proves the Uno has not reset
    t = millis();
    Serial.print(F("alive ")); Serial.print(t / 1000); Serial.println(F(" s, bus idle"));
  }
}
