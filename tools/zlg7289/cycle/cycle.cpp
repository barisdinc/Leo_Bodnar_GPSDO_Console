// ZLG7289A blanking test. Cycles through 4 modes forever, 15 s each.
// The leftmost digit shows the mode number: "M-123456".
//   1: written once, then the bus stays silent (same as diag 'n')
//   2: full rewrite every 100 ms (control registers + all digits, no reset)
//   3: only the control registers (blink/blank) rewritten every 100 ms
//   4: only the digit data rewritten every 100 ms
// If all digits blank in mode 1 but not in mode 2/3, the chip's blank register
// is being corrupted (noise on CS/CLK/DIO). If it blanks in every mode, the
// cause is on the panel (scan oscillator, digit drivers, enable line).
// Serial 115200 logs mode changes and key presses.
#include <Arduino.h>

const uint8_t PIN_CS = 7, PIN_CLK = 8, PIN_DIO = 9, PIN_KEY = 2;
const unsigned long PHASE_MS = 15000, REFRESH_MS = 100;

#define CMD_DEC0 0x80
#define CMD_BLINK 0x88
#define CMD_BLANK 0x98
#define CMD_RESET 0xA4
#define CMD_READKEY 0x15

static void writeByte(uint8_t b) {
  pinMode(PIN_DIO, OUTPUT);
  for (uint8_t i = 0; i < 8; i++, b <<= 1) {
    digitalWrite(PIN_DIO, (b & 0x80) ? HIGH : LOW);
    digitalWrite(PIN_CLK, HIGH); delayMicroseconds(10);
    digitalWrite(PIN_CLK, LOW);  delayMicroseconds(10);
  }
  digitalWrite(PIN_DIO, LOW);
}

static uint8_t readByte() {
  pinMode(PIN_DIO, INPUT_PULLUP);
  uint8_t b = 0;
  for (uint8_t i = 0; i < 8; i++) {
    digitalWrite(PIN_CLK, HIGH); delayMicroseconds(10);
    b = (b << 1) | digitalRead(PIN_DIO);
    digitalWrite(PIN_CLK, LOW);  delayMicroseconds(10);
  }
  pinMode(PIN_DIO, OUTPUT);
  digitalWrite(PIN_DIO, LOW);
  return b;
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

static uint8_t readKey() {
  digitalWrite(PIN_CS, LOW); delayMicroseconds(50);
  writeByte(CMD_READKEY);
  delayMicroseconds(30);
  uint8_t k = readByte();
  digitalWrite(PIN_CS, HIGH); delayMicroseconds(50);
  return k;
}

static uint8_t mode = 1;

static void writeControl() {
  cmdData(CMD_BLINK, 0xFF);  // no digit blinks
  cmdData(CMD_BLANK, 0xFF);  // all digits on
}

// Digit 0 is the rightmost. Shows "M-123456".
static void writeDigits() {
  cmdData(CMD_DEC0 + 7, mode);
  cmdData(CMD_DEC0 + 6, 0x0A);  // '-'
  for (uint8_t d = 0; d < 6; d++) cmdData(CMD_DEC0 + d, 6 - d);
}

static void startMode(uint8_t m) {
  mode = m;
  cmd(CMD_RESET);
  delay(5);
  writeControl();
  writeDigits();
  Serial.print(millis() / 1000); Serial.print(F(" s  mode ")); Serial.print(m);
  static const char* const names[] = {"", "written once, bus silent", "full rewrite every 100 ms",
                                      "control registers only every 100 ms", "digits only every 100 ms"};
  Serial.print(F(": ")); Serial.println(names[m]);
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_CS, OUTPUT);  digitalWrite(PIN_CS, HIGH);
  pinMode(PIN_CLK, OUTPUT); digitalWrite(PIN_CLK, LOW);
  pinMode(PIN_DIO, OUTPUT); digitalWrite(PIN_DIO, LOW);
  pinMode(PIN_KEY, INPUT_PULLUP);
  delay(100);
  Serial.println(F("ZLG7289 blanking cycle test, 15 s per mode"));
  startMode(1);
}

void loop() {
  static unsigned long phaseStart = millis(), lastRefresh = 0;
  static bool keyWasLow = false;
  unsigned long now = millis();

  if (now - phaseStart >= PHASE_MS) {
    phaseStart = now;
    startMode(mode % 4 + 1);
  }

  if (mode != 1 && now - lastRefresh >= REFRESH_MS) {
    lastRefresh = now;
    if (mode == 2 || mode == 3) writeControl();
    if (mode == 2 || mode == 4) writeDigits();
  }

  bool keyLow = !digitalRead(PIN_KEY);
  if (keyLow && !keyWasLow) {
    Serial.print(F("key 0x")); Serial.println(readKey(), HEX);
  }
  keyWasLow = keyLow;
}
