// ZLG7289A oscillator monitor. Pin 26 (CLKO) -> Uno D5 (Timer1 external clock T1).
// Writes "12345678" once (bus then silent), then counts CLKO edges in 10 ms windows.
// Every second prints min/avg/max frequency; any window below 50 % of the running
// average is printed at once as a DROP line with its time.
// Timer1 can count up to roughly 6 MHz on an Uno at 16 MHz.
#include <Arduino.h>

const uint8_t PIN_CS = 7, PIN_CLK = 8, PIN_DIO = 9, PIN_KEY = 2;
const unsigned long WINDOW_US = 10000;

static void writeByte(uint8_t b) {
  for (uint8_t i = 0; i < 8; i++, b <<= 1) {
    digitalWrite(PIN_DIO, (b & 0x80) ? HIGH : LOW);
    digitalWrite(PIN_CLK, HIGH); delayMicroseconds(10);
    digitalWrite(PIN_CLK, LOW);  delayMicroseconds(10);
  }
  digitalWrite(PIN_DIO, LOW);
}

static void cmdData(uint8_t c, uint8_t d) {
  digitalWrite(PIN_CS, LOW); delayMicroseconds(50);
  writeByte(c);
  delayMicroseconds(30);
  writeByte(d);
  digitalWrite(PIN_CS, HIGH); delayMicroseconds(50);
}

static void showNumber() {
  digitalWrite(PIN_CS, LOW); delayMicroseconds(50);
  writeByte(0xA4);  // reset
  digitalWrite(PIN_CS, HIGH);
  delay(5);
  cmdData(0x88, 0xFF);  // no blinking
  cmdData(0x98, 0xFF);  // all digits on
  uint32_t n = 12345678;
  for (uint8_t d = 0; d < 8; d++, n /= 10) cmdData(0x80 + d, n % 10);
}

static volatile uint16_t overflows = 0;
ISR(TIMER1_OVF_vect) { overflows++; }

static uint32_t edges() {
  uint8_t s = SREG;
  cli();
  uint16_t c = TCNT1;
  uint32_t o = overflows;
  if ((TIFR1 & _BV(TOV1)) && c < 0x8000) o++;  // overflow pending, not yet serviced
  SREG = s;
  return (o << 16) | c;
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_CS, OUTPUT);  digitalWrite(PIN_CS, HIGH);
  pinMode(PIN_CLK, OUTPUT); digitalWrite(PIN_CLK, LOW);
  pinMode(PIN_DIO, OUTPUT); digitalWrite(PIN_DIO, LOW);
  pinMode(PIN_KEY, INPUT_PULLUP);
  pinMode(5, INPUT);
  delay(100);
  showNumber();

  TCCR1A = 0;
  TCCR1B = _BV(CS12) | _BV(CS11) | _BV(CS10);  // external clock on T1 (D5), rising edge
  TCNT1 = 0;
  TIMSK1 = _BV(TOIE1);

  Serial.println(F("ZLG7289 CLKO monitor on D5. Display written once: 12345678"));
  Serial.println(F("each line = 1 s: min / avg / max kHz over 10 ms windows; DROP = window < 50 % of avg"));
}

void loop() {
  static uint32_t lastEdges = edges();
  static unsigned long lastUs = micros(), secStart = millis();
  static uint32_t fMin = 0xFFFFFFFF, fMax = 0, fSum = 0, nWin = 0, ref = 0;

  unsigned long now = micros();
  if (now - lastUs < WINDOW_US) return;
  uint32_t e = edges();
  uint32_t hz = (uint64_t)(e - lastEdges) * 1000000UL / (now - lastUs);
  lastEdges = e;
  lastUs = now;

  if (ref && hz < ref / 2) {
    Serial.print(F("DROP at ")); Serial.print(millis()); Serial.print(F(" ms: "));
    Serial.print(hz / 1000.0, 1); Serial.println(F(" kHz"));
  }
  if (hz < fMin) fMin = hz;
  if (hz > fMax) fMax = hz;
  fSum += hz;
  nWin++;

  if (millis() - secStart >= 1000) {
    uint32_t avg = fSum / nWin;
    if (avg > 1000) ref = avg;  // only trust a running clock as reference
    Serial.print(millis() / 1000); Serial.print(F(" s  "));
    Serial.print(fMin / 1000.0, 1); Serial.print(F(" / "));
    Serial.print(avg / 1000.0, 1); Serial.print(F(" / "));
    Serial.print(fMax / 1000.0, 1); Serial.print(F(" kHz  D5="));
    Serial.println(digitalRead(5));
    fMin = 0xFFFFFFFF; fMax = fSum = nWin = 0;
    secStart = millis();
  }
}
