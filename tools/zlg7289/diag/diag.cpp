// ZLG7289A / HD7279A interactive diagnostics. Single-character commands at 115200 baud:
//   h help   p pin check   r reset+init   t segment test (all on, blinking)
//   n show 12345678   8 all segments on (raw)   w digit numbers 0..7 (hex)
//   k read key once   K watch keys for 15 s   s timing scale x1/x2/x5/x10/x50
//   x try all 6 CS/CLK/DIO pin orders (perm N shows NNNNNNNN for 4 s)
//   1..6 select pin order N permanently
//   M monitor 30 s: Uno Vcc (bandgap) min/max per second + KEY pin glitches
#include <Arduino.h>

// Not const: the 'x' command tries every assignment of D7/D8/D9.
uint8_t PIN_CS = 7;
uint8_t PIN_CLK = 8;
uint8_t PIN_DIO = 9;
const uint8_t PERMS[6][3] = {{7, 8, 9}, {7, 9, 8}, {8, 7, 9}, {8, 9, 7}, {9, 7, 8}, {9, 8, 7}};
const uint8_t PIN_KEY = 2;

#define CMD_RESET 0xA4
#define CMD_TEST 0xBF
#define CMD_DEC0 0x80
#define CMD_DEC1 0xC8
#define CMD_RAW 0x90
#define CMD_BLINK 0x88
#define CMD_BLANK 0x98
#define CMD_READKEY 0x15

static uint8_t scale = 1;  // multiplies every delay
static void us(uint16_t t) { for (uint8_t i = 0; i < scale; i++) delayMicroseconds(t); }

static void writeByte(uint8_t b) {
  pinMode(PIN_DIO, OUTPUT);
  for (uint8_t i = 0; i < 8; i++) {
    digitalWrite(PIN_DIO, (b & 0x80) ? HIGH : LOW);
    digitalWrite(PIN_CLK, HIGH); us(10);
    digitalWrite(PIN_CLK, LOW);  us(10);
    b <<= 1;
  }
  digitalWrite(PIN_DIO, LOW);
}

static uint8_t readByte() {
  pinMode(PIN_DIO, INPUT_PULLUP);
  uint8_t b = 0;
  for (uint8_t i = 0; i < 8; i++) {
    digitalWrite(PIN_CLK, HIGH); us(10);
    b = (b << 1) | (digitalRead(PIN_DIO) ? 1 : 0);
    digitalWrite(PIN_CLK, LOW);  us(10);
  }
  return b;
}

static void cmd(uint8_t c) {
  digitalWrite(PIN_CS, LOW); us(50);
  writeByte(c);
  digitalWrite(PIN_CS, HIGH);
  us(50);
}

static void cmdData(uint8_t c, uint8_t d) {
  digitalWrite(PIN_CS, LOW); us(50);
  writeByte(c);
  us(30);
  writeByte(d);
  digitalWrite(PIN_CS, HIGH);
  us(50);
}

static uint8_t readKey() {
  digitalWrite(PIN_CS, LOW); us(50);
  writeByte(CMD_READKEY);
  us(30);
  uint8_t k = readByte();
  digitalWrite(PIN_CS, HIGH);
  pinMode(PIN_DIO, OUTPUT);
  digitalWrite(PIN_DIO, LOW);
  return k;
}

static void init_chip() {
  cmd(CMD_RESET);
  delay(5);
  cmdData(CMD_BLINK, 0xFF);
  cmdData(CMD_BLANK, 0xFF);
}

static void restore_pins() {
  pinMode(PIN_CS, OUTPUT);  digitalWrite(PIN_CS, HIGH);
  pinMode(PIN_CLK, OUTPUT); digitalWrite(PIN_CLK, LOW);
  pinMode(PIN_DIO, OUTPUT); digitalWrite(PIN_DIO, LOW);
  pinMode(PIN_KEY, INPUT_PULLUP);
}

// Is something actively driving the pin? Pre-charge the line to the opposite
// level, release it (no pull-up) and see whether it comes back on its own.
static const char* drive_state(uint8_t pin) {
  pinMode(pin, OUTPUT); digitalWrite(pin, LOW); delayMicroseconds(200);
  pinMode(pin, INPUT);  delayMicroseconds(300);
  bool rises = digitalRead(pin);
  pinMode(pin, OUTPUT); digitalWrite(pin, HIGH); delayMicroseconds(200);
  pinMode(pin, INPUT);  delayMicroseconds(300);
  bool falls = !digitalRead(pin);
  pinMode(pin, INPUT_PULLUP); delayMicroseconds(300);
  bool pu = digitalRead(pin);
  if (rises && !falls) return "driven HIGH";
  if (falls && !rises) return pu ? "pulled LOW (weak)" : "driven LOW";
  if (!rises && !falls) return pu ? "floating (nothing drives it)" : "?? LOW with pull-up";
  return "unstable / noisy";
}

static void pin_check() {
  Serial.println(F("--- pin check (released, no pull-up) ---"));
  digitalWrite(PIN_CS, HIGH);
  Serial.print(F("KEY D2: ")); Serial.println(drive_state(PIN_KEY));
  Serial.print(F("DIO D9: ")); Serial.println(drive_state(PIN_DIO));
  Serial.print(F("CLK D8: ")); Serial.println(drive_state(PIN_CLK));
  Serial.print(F("CS  D7: ")); Serial.println(drive_state(PIN_CS));
  Serial.println(F("(KEY should be 'driven HIGH' when the chip is powered and no key is pressed;"));
  Serial.println(F(" CS/CLK are chip inputs, 'floating' is normal there.)"));
  restore_pins();
}

static void set_perm(uint8_t i) {
  pinMode(PIN_CS, INPUT); pinMode(PIN_CLK, INPUT); pinMode(PIN_DIO, INPUT);
  PIN_CS = PERMS[i][0]; PIN_CLK = PERMS[i][1]; PIN_DIO = PERMS[i][2];
  restore_pins();
  Serial.print(F("perm ")); Serial.print(i + 1);
  Serial.print(F(": CS=D")); Serial.print(PIN_CS);
  Serial.print(F(" CLK=D")); Serial.print(PIN_CLK);
  Serial.print(F(" DIO=D")); Serial.println(PIN_DIO);
}

static void show_all(uint8_t v) {
  init_chip();
  for (uint8_t d = 0; d < 8; d++) cmdData(CMD_DEC0 + d, v);
}

// Uno's own Vcc in mV, measured against the 1.1 V bandgap.
static uint16_t read_vcc() {
  ADMUX = _BV(REFS0) | _BV(MUX3) | _BV(MUX2) | _BV(MUX1);
  ADCSRA |= _BV(ADSC);
  while (ADCSRA & _BV(ADSC)) {}
  uint16_t a = ADC;
  return a ? (uint16_t)(1125300UL / a) : 0;
}

static void monitor() {
  Serial.println(F("monitor 30 s: each line = 1 s, Vcc min/max mV, KEY low pulses"));
  read_vcc(); delay(5);  // let the bandgap mux settle
  for (uint8_t sec = 0; sec < 30; sec++) {
    uint16_t vmin = 65535, vmax = 0, lows = 0;
    bool last = digitalRead(PIN_KEY);
    unsigned long t = millis();
    while (millis() - t < 1000) {
      uint16_t v = read_vcc();
      if (v < vmin) vmin = v;
      if (v > vmax) vmax = v;
      bool k = digitalRead(PIN_KEY);
      if (!k && last) lows++;
      last = k;
    }
    Serial.print(sec); Serial.print(F(" s  Vcc ")); Serial.print(vmin);
    Serial.print('-'); Serial.print(vmax); Serial.print(F(" mV  KEYlow ")); Serial.println(lows);
  }
  Serial.println(F("done"));
}

static void help() {
  Serial.println(F("cmds: h help | p pins | r reset | t test | n 12345678 | 8 all segs | w digits 0-7"));
  Serial.println(F("      k read key | K watch keys 15s | s timing scale | x try pin orders | 1-6 set order"));
}

void setup() {
  Serial.begin(115200);
  restore_pins();
  delay(100);
  Serial.println(F("ZLG7289 DIAG ready"));
  help();
  pin_check();
}

void loop() {
  if (!Serial.available()) return;
  char c = Serial.read();
  switch (c) {
    case 'h': help(); break;
    case 'p': pin_check(); break;
    case 'r': init_chip(); Serial.println(F("OK reset+init")); break;
    case 't': cmd(CMD_TEST); Serial.println(F("OK test: all segments should light/blink")); break;
    case 'n': {
      init_chip();
      uint32_t n = 12345678;
      for (uint8_t d = 0; d < 8; d++, n /= 10) cmdData(CMD_DEC0 + d, n % 10);
      Serial.println(F("OK 12345678"));
      break;
    }
    case '8':
      init_chip();
      for (uint8_t d = 0; d < 8; d++) cmdData(CMD_RAW + d, 0xFF);
      Serial.println(F("OK all segments on (raw)"));
      break;
    case 'w':
      init_chip();
      for (uint8_t d = 0; d < 8; d++) cmdData(CMD_DEC1 + d, d);
      Serial.println(F("OK digit n shows n"));
      break;
    case 'k': {
      uint8_t k = readKey();
      Serial.print(F("key=0x")); Serial.print(k, HEX);
      Serial.print(F(" KEYpin=")); Serial.println(digitalRead(PIN_KEY));
      break;
    }
    case 'K': {
      Serial.println(F("watching keys 15 s..."));
      unsigned long t = millis();
      bool last = HIGH;
      while (millis() - t < 15000) {
        bool kp = digitalRead(PIN_KEY);
        if (kp != last) {
          Serial.print(millis() - t); Serial.print(F(" ms KEYpin=")); Serial.print(kp);
          if (kp == LOW) { Serial.print(F(" key=0x")); Serial.print(readKey(), HEX); }
          Serial.println();
          last = kp;
        }
      }
      Serial.println(F("done"));
      break;
    }
    case 'M': monitor(); break;
    case 's':
      scale = scale == 1 ? 2 : scale == 2 ? 5 : scale == 5 ? 10 : scale == 10 ? 50 : 1;
      Serial.print(F("OK timing scale x")); Serial.println(scale);
      break;
    case 'x':
      for (uint8_t i = 0; i < 6; i++) {
        set_perm(i);
        show_all(i + 1);
        delay(4000);
      }
      set_perm(0);
      Serial.println(F("done"));
      break;
    case '1': case '2': case '3': case '4': case '5': case '6':
      set_perm(c - '1');
      show_all(c - '0');
      break;
    default: break;
  }
}
