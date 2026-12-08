// Leo Bodnar GPS Reference Clock (USB 1dd2:2210) - protocol and PLL math.
//
// Hardware independent: compiles for the Pico and on a PC (host tests).
// Protocol reference: https://github.com/hamarituc/lbgpsdo (GPLv3 Python),
// confirmed against a firmware 1.17 unit and the vendor app V9.12.
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace gpsdo {

constexpr uint16_t DEVICE_VID = 0x1DD2;
constexpr uint16_t DEVICE_PID = 0x2210;

constexpr size_t FEATURE_LEN = 60;  // feature report (config), no report id
constexpr size_t STATUS_LEN = 64;   // interrupt IN report (status)

// Command codes, first byte of a SET_FEATURE report.
enum Command : uint8_t {
  CMD_OUTPUT = 1,    // arg: bit0 = out1 enable, bit1 = out2 enable
  CMD_IDENTIFY = 2,  // arg: output bit to blink its LED, 0 = stop
  CMD_LEVEL = 3,     // arg: 0..3 = 8/16/24/32 mA
  CMD_PLL = 4,       // arg: PLL settings, same layout as the config bytes 2..20
};

// Si5328 limits (see lbgpsdo for sources).
constexpr uint32_t FIN_MIN = 10000, FIN_MAX = 16000000;
constexpr uint32_t F3_MIN = 10000, F3_MAX = 2000000;
constexpr uint64_t FOSC_MIN = 4850000000ULL, FOSC_MAX = 5670000000ULL;
constexpr uint32_t FOUT_MIN = 450, FOUT_MAX = 808000000;
constexpr uint32_t N3_MAX = 1u << 19;
constexpr uint32_t NLS_MAX = 1u << 20;

struct Config {
  bool out1 = false, out2 = false;
  uint8_t level = 0;     // 0..3 -> 8/16/24/32 mA
  uint32_t fin = 0;      // GPS reference (u-blox timepulse), Hz
  uint32_t n3 = 1;       // input divider          (vendor app: N31)
  uint8_t n2_hs = 4;     // feedback high speed    4..11
  uint32_t n2_ls = 2;    // feedback low speed     even
  uint8_t n1_hs = 4;     // output common divider  4..11
  uint32_t nc1_ls = 2;   // output 1 divider       1 or even
  uint32_t nc2_ls = 2;   // output 2 divider       1 or even
  uint8_t skew = 0;      // phase shift
  uint8_t bw = 15;       // BWSEL
};

struct Status {
  uint8_t loss_count = 0;
  bool sat_lock = false;
  bool pll_lock = false;
  uint8_t raw_flags = 0;
};

inline int level_ma(uint8_t level) { return 8 * ((level & 3) + 1); }

// Feature report (60 bytes) <-> Config.
bool decode_config(const uint8_t* buf, size_t len, Config& out);
// Builds the 60-byte SET_FEATURE payloads.
void encode_pll(const Config& c, uint8_t out[FEATURE_LEN]);
void encode_level(uint8_t level, uint8_t out[FEATURE_LEN]);
void encode_output(bool out1, bool out2, uint8_t out[FEATURE_LEN]);
void encode_identify(uint8_t output_bits, uint8_t out[FEATURE_LEN]);

bool decode_status(const uint8_t* buf, size_t len, Status& out);

// Frequency plan. Frequencies as doubles for display; the exact values are
// fosc = fin * n2_hs * n2_ls / n3 and fout = fosc / (n1_hs * ncX_ls).
struct Plan {
  double f3, fosc, fout1, fout2;
};
Plan plan(const Config& c);

// Returns nullptr if the configuration is within the limits, otherwise a
// short English reason.
const char* validate(const Config& c);

// "Find" as in the vendor app: computes N3, N2_HS, N2_LS, N1_HS, NC1_LS and
// NC2_LS so that both outputs are exactly f1 and f2 Hz with the GPS
// reference `fin` unchanged. Prefers the highest phase detector frequency F3.
// On success, writes the dividers into `c` (other fields untouched).
bool find(uint32_t fin, uint32_t f1, uint32_t f2, Config& c);

// For when find() fails because the two outputs cannot share N1_HS: keeps
// output `fixed_out` (1 or 2) exactly at `f_fixed` and brings the other output
// as close as possible to `f_target`. Writes the dividers into `c` and the
// frequency the other output gets into `f_other`. `budget` caps the number of
// candidates tried (bounds the run time on the Pico).
bool find_near(uint32_t fin, int fixed_out, uint32_t f_fixed, uint32_t f_target, Config& c,
               double& f_other, uint32_t budget = 200000);

}  // namespace gpsdo
