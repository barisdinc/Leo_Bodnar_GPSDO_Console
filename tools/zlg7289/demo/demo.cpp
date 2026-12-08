// ZLG7289A fast animation demo with key detection.
// Raw segment mode, whole display rewritten every 20 ms (stable only with refresh).
// Scenes change every 5 s; ANY key press shows "bAS  NN" (NN = key code 00..63)
// for 0.7 s and then jumps to the next scene. Key codes are logged on serial.
//   0 scroll left            1 scroll right          2 ping-pong (back and forth)
//   3 reversed text           4 upside-down text      5 mirrored text
//   6 negative flash          7 explode from centre   8 knight rider
//   9 two snakes, opposite   10 millisecond counter
#include <Arduino.h>

const uint8_t PIN_CS = 7, PIN_CLK = 8, PIN_DIO = 9, PIN_KEY = 2;
const unsigned long FRAME_MS = 20, SCENE_MS = 5000, KEY_SHOW_MS = 700;

// Raw mode segment bits: DP A B C D E F G = bit7 .. bit0
#define SEG_A 0x40
#define SEG_B 0x20
#define SEG_C 0x10
#define SEG_D 0x08
#define SEG_E 0x04
#define SEG_F 0x02
#define SEG_G 0x01
#define SEG_DP 0x80

static const uint8_t DIGITS[10] = {0x7E, 0x30, 0x6D, 0x79, 0x33, 0x5B, 0x5F, 0x70, 0x7F, 0x7B};
// Best 7-segment approximation of A..Z (case-insensitive)
static const uint8_t LETTERS[26] = {
    0x77, 0x1F, 0x4E, 0x3D, 0x4F, 0x47, 0x5E, 0x37, 0x06, 0x3C, 0x37, 0x0E, 0x76,  // A..M
    0x15, 0x7E, 0x67, 0x73, 0x05, 0x5B, 0x0F, 0x3E, 0x3E, 0x3E, 0x37, 0x3B, 0x6D}; // N..Z

static uint8_t glyph(char c) {
  if (c >= '0' && c <= '9') return DIGITS[c - '0'];
  if (c >= 'a' && c <= 'z') c -= 32;
  if (c >= 'A' && c <= 'Z') return LETTERS[c - 'A'];
  if (c == '-') return SEG_G;
  if (c == '_') return SEG_D;
  return 0;
}

// Rotate a digit 180 degrees: A<->D, B<->E, C<->F
static uint8_t rot180(uint8_t s) {
  uint8_t r = s & (SEG_G | SEG_DP);
  if (s & SEG_A) r |= SEG_D;
  if (s & SEG_D) r |= SEG_A;
  if (s & SEG_B) r |= SEG_E;
  if (s & SEG_E) r |= SEG_B;
  if (s & SEG_C) r |= SEG_F;
  if (s & SEG_F) r |= SEG_C;
  return r;
}

// Mirror a digit left-right: B<->F, C<->E
static uint8_t mirror(uint8_t s) {
  uint8_t r = s & (SEG_A | SEG_D | SEG_G | SEG_DP);
  if (s & SEG_B) r |= SEG_F;
  if (s & SEG_F) r |= SEG_B;
  if (s & SEG_C) r |= SEG_E;
  if (s & SEG_E) r |= SEG_C;
  return r;
}

// --- bus ---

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
  writeByte(0x15);
  delayMicroseconds(30);
  uint8_t k = readByte();
  digitalWrite(PIN_CS, HIGH); delayMicroseconds(50);
  return k;
}

// buf[0] = leftmost digit, raw segment bits
static uint8_t buf[8];

static void flush() {
  cmdData(0x88, 0xFF);  // no blinking
  cmdData(0x98, 0xFF);  // all digits on
  for (uint8_t i = 0; i < 8; i++) cmdData(0x90 + (7 - i), buf[i]);  // digit 0 = rightmost
}

static void clearBuf() { memset(buf, 0, sizeof buf); }

// --- text helpers ---

static const char TXT1[] = "        GPSDO CONSOLE ";
static const char TXT2[] = "LEO BODNAR GPS REFERENCE";
static const char TXT3[] = "        HELLO 123 ";

// The 8 characters of msg starting at off (wrapping), as glyphs.
static void window(const char* msg, uint8_t len, uint16_t off) {
  for (uint8_t i = 0; i < 8; i++) buf[i] = glyph(msg[(off + i) % len]);
}

// --- scenes; t = ms since the scene started ---

static void sScrollLeft(unsigned long t) {
  window(TXT1, sizeof TXT1 - 1, t / 110);
}

static void sScrollRight(unsigned long t) {
  const uint8_t len = sizeof TXT1 - 1;
  window(TXT1, len, len - (t / 110) % len);
}

static void sPingPong(unsigned long t) {
  const uint8_t span = sizeof TXT2 - 1 - 8;
  uint16_t p = (t / 120) % (2 * span);
  window(TXT2, sizeof TXT2 - 1, p <= span ? p : 2 * span - p);
}

// Characters in reverse order ("ters"), moving left
static void sReversed(unsigned long t) {
  const uint8_t len = sizeof TXT1 - 1;
  uint16_t off = t / 110;
  for (uint8_t i = 0; i < 8; i++) buf[i] = glyph(TXT1[len - 1 - (off + i) % len]);
}

// Reads correctly with the panel turned upside down
static void sUpsideDown(unsigned long t) {
  window(TXT1, sizeof TXT1 - 1, t / 110);
  uint8_t tmp[8];
  for (uint8_t i = 0; i < 8; i++) tmp[7 - i] = rot180(buf[i]);
  memcpy(buf, tmp, 8);
}

// Reads correctly in a mirror
static void sMirror(unsigned long t) {
  window(TXT1, sizeof TXT1 - 1, t / 110);
  uint8_t tmp[8];
  for (uint8_t i = 0; i < 8; i++) tmp[7 - i] = mirror(buf[i]);
  memcpy(buf, tmp, 8);
}

// "HELLO 12" alternating with its negative
static void sNegative(unsigned long t) {
  const char* s = "HELLO 12";
  bool neg = (t / 160) % 2;
  for (uint8_t i = 0; i < 8; i++) {
    uint8_t g = glyph(s[i]);
    buf[i] = neg ? (~g & 0x7F) : g;
  }
}

// Bars grow from the centre outward and shrink back
static void sExplode(unsigned long t) {
  uint8_t step = (t / 60) % 8;            // 0..7
  uint8_t r = step < 4 ? step : 7 - step;  // 0..3..0
  clearBuf();
  for (uint8_t k = 0; k <= r; k++) {
    uint8_t g = k == r ? 0x7F : SEG_G;     // outer ring full "8", inner dashes
    buf[3 - k] = g;
    buf[4 + k] = g;
  }
}

// Bouncing light with a fading tail (shorter segments for the tail)
static void sKnightRider(unsigned long t) {
  uint8_t p = (t / 45) % 14;
  uint8_t pos = p < 8 ? p : 14 - p;
  int8_t dir = p < 8 ? -1 : 1;  // tail is behind the movement
  clearBuf();
  buf[pos] = 0x7F;
  int8_t t1 = pos + dir, t2 = pos + 2 * dir;
  if (t1 >= 0 && t1 < 8) buf[t1] = SEG_G | SEG_A | SEG_D;
  if (t2 >= 0 && t2 < 8) buf[t2] = SEG_G;
}

// Edge path: tops left->right, right side down, bottoms right->left, left side up.
static void pathPos(uint8_t p, uint8_t& digit, uint8_t& seg) {
  if (p < 8)        { digit = p;      seg = SEG_A; }
  else if (p == 8)  { digit = 7;      seg = SEG_B; }
  else if (p == 9)  { digit = 7;      seg = SEG_C; }
  else if (p < 18)  { digit = 17 - p; seg = SEG_D; }
  else if (p == 18) { digit = 0;      seg = SEG_E; }
  else              { digit = 0;      seg = SEG_F; }
}

static void sTwoSnakes(unsigned long t) {
  const uint8_t N = 20, TAIL = 4;
  uint8_t h = (t / 35) % N;
  clearBuf();
  for (uint8_t k = 0; k < TAIL; k++) {
    uint8_t d, s;
    pathPos((h + N - k) % N, d, s);           // clockwise
    buf[d] |= s;
    pathPos((N - h + k + 10) % N, d, s);      // counter-clockwise, starts opposite
    buf[d] |= s;
  }
}

static void sMillis(unsigned long t) {
  uint32_t n = t;
  for (int8_t i = 7; i >= 0; i--, n /= 10) buf[i] = DIGITS[n % 10];
  buf[4] |= SEG_DP;  // seconds.milliseconds
}

typedef void (*Scene)(unsigned long);
static const Scene SCENES[] = {sScrollLeft, sScrollRight, sPingPong, sReversed, sUpsideDown, sMirror,
                               sNegative,   sExplode,     sKnightRider, sTwoSnakes, sMillis};
static const char* const NAMES[] = {"scroll left", "scroll right", "ping-pong", "reversed text",
                                    "upside down", "mirrored", "negative flash", "explode",
                                    "knight rider", "two snakes", "ms counter"};
const uint8_t NSCENES = sizeof SCENES / sizeof SCENES[0];

static void showKey(uint8_t key, unsigned long since) {
  clearBuf();
  buf[0] = glyph('B'); buf[1] = glyph('A'); buf[2] = glyph('S');
  if (key > 0x3F) { buf[6] = buf[7] = SEG_G; }  // 0xFF = no key
  else { buf[6] = DIGITS[key / 10]; buf[7] = DIGITS[key % 10]; }
  if ((since / 100) % 2) for (uint8_t i = 0; i < 3; i++) buf[i] |= SEG_DP;  // sparkle
}

static uint8_t scene = 0;
static unsigned long sceneStart = 0;

static void nextScene(unsigned long now) {
  scene = (scene + 1) % NSCENES;
  sceneStart = now;
  Serial.print(F("scene ")); Serial.print(scene); Serial.print(F(": ")); Serial.println(NAMES[scene]);
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_CS, OUTPUT);  digitalWrite(PIN_CS, HIGH);
  pinMode(PIN_CLK, OUTPUT); digitalWrite(PIN_CLK, LOW);
  pinMode(PIN_DIO, OUTPUT); digitalWrite(PIN_DIO, LOW);
  pinMode(PIN_KEY, INPUT_PULLUP);
  delay(200);
  cmd(0xA4);
  delay(5);
  Serial.println(F("ZLG7289 fast demo. Any key: show code, then next scene."));
  sceneStart = millis();
}

void loop() {
  static unsigned long lastFrame = 0, keyAt = 0;
  static uint8_t key = 0xFF;
  static bool keyWasLow = false, keyShown = false;
  unsigned long now = millis();

  bool keyLow = !digitalRead(PIN_KEY);
  if (keyLow && !keyWasLow) {
    key = readKey();
    if (key <= 0x3F) {  // ignore the 0xFF glitch at power-up
      keyAt = now;
      keyShown = true;
      Serial.print(F("key ")); Serial.print(key); Serial.print(F(" (0x")); Serial.print(key, HEX);
      Serial.println(')');
    }
  }
  keyWasLow = keyLow;

  if (now - lastFrame < FRAME_MS) return;
  lastFrame = now;

  if (keyShown) {
    if (now - keyAt < KEY_SHOW_MS) {
      showKey(key, now - keyAt);
      flush();
      return;
    }
    keyShown = false;
    nextScene(now);
  }
  if (now - sceneStart >= SCENE_MS) nextScene(now);
  SCENES[scene](now - sceneStart);
  flush();
}
