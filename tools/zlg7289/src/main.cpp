#include <Arduino.h>

// ZLG7289A (HD7279A uyumlu) 8 haneli 7-segment + tus paneli surucusu
// Arduino (5V) icin bit-bang. Pinleri kendi baglantina gore degistir.

const uint8_t PIN_CS  = 7;
const uint8_t PIN_CLK = 8;
const uint8_t PIN_DIO = 9;
const uint8_t PIN_KEY = 2;   // panelin INT ucu (ZLG'nin KEY cikisi), tusa basilinca LOW

// ---------------- CALISMA MODU ----------------
// 1 = Sabit sayi testi: ekranda 12345678 durur, hicbir sey guncellenmez.
//     Titreme hala varsa sorun donanimda (4051, besleme, osilator).
// 0 = Sayac modu: sayi saniyede 1 artar, ekran SADECE deger degisince yazilir.
#define STATIC_TEST 1

// --- Komutlar ---
#define CMD_RESET     0xA4   // ekrani ve tum ozellikleri temizle
#define CMD_TEST      0xBF   // tum segmentler yanar + yanip soner
#define CMD_SHL       0xA0   // sola kaydir
#define CMD_SHR       0xA1   // saga kaydir
#define CMD_ROTL      0xA2   // sola dondur
#define CMD_ROTR      0xA3   // saga dondur
#define CMD_DEC0      0x80   // +hane: BCD kod cozme (0-9, -, E, H, L, P, bos)
#define CMD_DEC1      0xC8   // +hane: HEX kod cozme (0-F)
#define CMD_RAW       0x90   // +hane: kod cozme yok, segmentleri dogrudan yaz
#define CMD_BLINK     0x88   // veri: bit=0 -> o hane yanip soner, 0xFF = hicbiri
#define CMD_BLANK     0x98   // veri: bit=1 -> goster, 0 -> sondur
#define CMD_SEG_ON    0xE0   // veri: segment adresi (hane*8 + segment)
#define CMD_SEG_OFF   0xC0
#define CMD_READKEY   0x15   // cevap: 0x00-0x3F tus kodu, 0xFF = tus yok

// RAW modda segment bitleri: DP A B C D E F G  (bit7 ... bit0)
#define SEG_DP 0x80
#define SEG_A  0x40
#define SEG_B  0x20
#define SEG_C  0x10
#define SEG_D  0x08
#define SEG_E  0x04
#define SEG_F  0x02
#define SEG_G  0x01

// Zamanlamalar bilerek genis tutuldu (datasheet'teki minimumlarin ustunde).
// Iletisim hatasi suphesi varsa bu degerleri 2 katina cikar.
static inline void tCS()   { delayMicroseconds(50); }
static inline void tBit()  { delayMicroseconds(10); }
static inline void tByte() { delayMicroseconds(30); }

static void writeByte(uint8_t b) {
  pinMode(PIN_DIO, OUTPUT);
  for (uint8_t i = 0; i < 8; i++) {           // MSB once
    digitalWrite(PIN_DIO, (b & 0x80) ? HIGH : LOW);
    digitalWrite(PIN_CLK, HIGH); tBit();
    digitalWrite(PIN_CLK, LOW);  tBit();
    b <<= 1;
  }
  digitalWrite(PIN_DIO, LOW);
}

static uint8_t readByte() {
  pinMode(PIN_DIO, INPUT_PULLUP);
  uint8_t b = 0;
  for (uint8_t i = 0; i < 8; i++) {
    digitalWrite(PIN_CLK, HIGH); tBit();
    b = (b << 1) | (digitalRead(PIN_DIO) ? 1 : 0);
    digitalWrite(PIN_CLK, LOW);  tBit();
  }
  return b;
}

void zlgCmd(uint8_t cmd) {
  digitalWrite(PIN_CS, LOW); tCS();
  writeByte(cmd);
  digitalWrite(PIN_CS, HIGH);
}

void zlgCmdData(uint8_t cmd, uint8_t data) {
  digitalWrite(PIN_CS, LOW); tCS();
  writeByte(cmd);
  tByte();
  writeByte(data);
  digitalWrite(PIN_CS, HIGH);
}

uint8_t zlgReadKey() {
  digitalWrite(PIN_CS, LOW); tCS();
  writeByte(CMD_READKEY);
  tByte();
  uint8_t k = readByte();
  digitalWrite(PIN_CS, HIGH);
  pinMode(PIN_DIO, OUTPUT);
  return k;
}

// hane: 0..7 (hangi fiziksel haneye denk geldigini deneyerek gor)
void zlgDigitHex(uint8_t digit, uint8_t val, bool dp = false) {
  zlgCmdData(CMD_DEC1 + (digit & 7), (val & 0x0F) | (dp ? 0x80 : 0));
}

void zlgDigitRaw(uint8_t digit, uint8_t segs) {
  zlgCmdData(CMD_RAW + (digit & 7), segs);
}

// 8 haneli ondalik sayi goster, bastaki sifirlari sondurur.
// Sadece degisen haneleri yazar (gereksiz yazma = gereksiz trafik).
uint8_t shown[8] = {0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE};

void zlgShowNumber(uint32_t n) {
  for (uint8_t d = 0; d < 8; d++) {
    uint8_t v = (n == 0 && d > 0) ? 0xFF : (n % 10);   // 0xFF = bos hane
    if (v != shown[d]) {
      if (v == 0xFF) zlgDigitRaw(d, 0x00);
      else           zlgCmdData(CMD_DEC0 + d, v);
      shown[d] = v;
    }
    n /= 10;
  }
}

void zlgInit() {
  delay(50);                       // yonganin kendi reset'i icin bekle
  zlgCmd(CMD_RESET);
  delay(5);
  zlgCmdData(CMD_BLINK, 0xFF);     // hicbir hane yanip sonmesin
  zlgCmdData(CMD_BLANK, 0xFF);     // tum haneler gorunur
  for (uint8_t d = 0; d < 8; d++) shown[d] = 0xEE;
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_CS, OUTPUT);  digitalWrite(PIN_CS, HIGH);
  pinMode(PIN_CLK, OUTPUT); digitalWrite(PIN_CLK, LOW);
  pinMode(PIN_DIO, OUTPUT); digitalWrite(PIN_DIO, LOW);
  pinMode(PIN_KEY, INPUT_PULLUP);

  zlgInit();

  zlgCmd(CMD_TEST);                // 1 sn tum segmentler: display saglam mi?
  delay(1000);
  zlgInit();                       // test modundan cik, her seyi temizle

#if STATIC_TEST
  zlgShowNumber(12345678);
  Serial.println(F("STATIC_TEST: ekranda 12345678 sabit durmali."));
  Serial.println(F("Hala titriyorsa: 4051 devrede mi, besleme, RC osilator?"));
#else
  // Hane sirasini gormek icin: her haneye kendi numarasini yaz
  for (uint8_t d = 0; d < 8; d++) zlgDigitHex(d, d);
  Serial.println(F("Haneler 0-7 numarali. Tuslara bas, kodlari not al."));
  delay(3000);
  for (uint8_t d = 0; d < 8; d++) shown[d] = 0xEE;
#endif
}

uint32_t counter = 0;
unsigned long lastTick = 0;

void loop() {
  // Tuslar: KEY ucu LOW iken oku (her iki modda da calisir)
  if (digitalRead(PIN_KEY) == LOW) {
    uint8_t k = zlgReadKey();
    if (k != 0xFF) {
      Serial.print(F("Tus kodu: 0x"));
      Serial.println(k, HEX);
      // Tus kodlarini ogrendikten sonra burada switch(k) ile isle
    }
    while (digitalRead(PIN_KEY) == LOW) {}   // birakilana kadar bekle
    delay(20);
  }

#if !STATIC_TEST
  if (millis() - lastTick >= 1000) {          // saniyede 1 artis
    lastTick = millis();
    zlgShowNumber(counter++);
  }
#endif
}
