#include "gpsdo.h"

#include <math.h>

#include <string.h>

namespace gpsdo {

static uint32_t rd24(const uint8_t* b) { return b[0] | b[1] << 8 | (uint32_t)b[2] << 16; }
static void wr24(uint8_t* b, uint32_t v) {
  b[0] = v & 0xff;
  b[1] = (v >> 8) & 0xff;
  b[2] = (v >> 16) & 0xff;
}

bool decode_config(const uint8_t* b, size_t len, Config& c) {
  if (len < 21) return false;
  c.out1 = b[0] & 0x01;
  c.out2 = b[0] & 0x02;
  c.level = b[1] & 0x03;
  c.fin = rd24(b + 2);
  c.n3 = rd24(b + 5) + 1;
  c.n2_hs = b[8] + 4;
  c.n2_ls = rd24(b + 9) + 1;
  c.n1_hs = b[12] + 4;
  c.nc1_ls = rd24(b + 13) + 1;
  c.nc2_ls = rd24(b + 16) + 1;
  c.skew = b[19];
  c.bw = b[20];
  return true;
}

void encode_pll(const Config& c, uint8_t o[FEATURE_LEN]) {
  memset(o, 0, FEATURE_LEN);
  o[0] = CMD_PLL;
  wr24(o + 1, c.fin);
  wr24(o + 4, c.n3 - 1);
  o[7] = c.n2_hs - 4;
  wr24(o + 8, c.n2_ls - 1);
  o[11] = c.n1_hs - 4;
  wr24(o + 12, c.nc1_ls - 1);
  wr24(o + 15, c.nc2_ls - 1);
  o[18] = c.skew;
  o[19] = c.bw;
}

void encode_level(uint8_t level, uint8_t o[FEATURE_LEN]) {
  memset(o, 0, FEATURE_LEN);
  o[0] = CMD_LEVEL;
  o[1] = level & 3;
}

void encode_output(bool out1, bool out2, uint8_t o[FEATURE_LEN]) {
  memset(o, 0, FEATURE_LEN);
  o[0] = CMD_OUTPUT;
  o[1] = (out1 ? 1 : 0) | (out2 ? 2 : 0);
}

void encode_identify(uint8_t bits, uint8_t o[FEATURE_LEN]) {
  memset(o, 0, FEATURE_LEN);
  o[0] = CMD_IDENTIFY;
  o[1] = bits;
}

bool decode_status(const uint8_t* b, size_t len, Status& s) {
  if (len < 2) return false;
  s.loss_count = b[0];
  s.raw_flags = b[1];
  s.sat_lock = !(b[1] & 0x01);
  s.pll_lock = !(b[1] & 0x02);
  return true;
}

Plan plan(const Config& c) {
  Plan p{};
  if (!c.n3 || !c.n1_hs || !c.nc1_ls || !c.nc2_ls) return p;
  p.f3 = (double)c.fin / c.n3;
  p.fosc = p.f3 * c.n2_hs * c.n2_ls;
  p.fout1 = p.fosc / (c.n1_hs * (double)c.nc1_ls);
  p.fout2 = p.fosc / (c.n1_hs * (double)c.nc2_ls);
  return p;
}

static bool ls_ok(uint32_t v) { return v >= 1 && v <= NLS_MAX && (v == 1 || v % 2 == 0); }

const char* validate(const Config& c) {
  if (c.fin < FIN_MIN || c.fin > FIN_MAX) return "GPS ref out of range";
  if (c.n3 < 1 || c.n3 > N3_MAX) return "N3 out of range";
  if (c.n2_hs < 4 || c.n2_hs > 11) return "N2_HS out of range";
  if (c.n2_ls < 2 || c.n2_ls > NLS_MAX || c.n2_ls % 2) return "N2_LS invalid";
  if (c.n1_hs < 4 || c.n1_hs > 11) return "N1_HS out of range";
  if (!ls_ok(c.nc1_ls)) return "NC1_LS invalid";
  if (!ls_ok(c.nc2_ls)) return "NC2_LS invalid";
  if (c.bw > 15) return "BW out of range";
  uint32_t skewmax = c.nc2_ls > 2 ? c.nc2_ls - 2 : 0;
  if (c.skew > skewmax) return "SKEW too large";
  Plan p = plan(c);
  if (p.f3 < F3_MIN || p.f3 > F3_MAX) return "F3 out of range";
  if (p.fosc < FOSC_MIN || p.fosc > FOSC_MAX) return "Fosc out of range";
  if (p.fout1 < FOUT_MIN || p.fout1 > FOUT_MAX) return "Out1 out of range";
  if (p.fout2 < FOUT_MIN || p.fout2 > FOUT_MAX) return "Out2 out of range";
  return nullptr;
}

static uint64_t gcd64(uint64_t a, uint64_t b) {
  while (b) {
    uint64_t t = a % b;
    a = b;
    b = t;
  }
  return a;
}

// lcm(a, b), or 0 if it exceeds `limit`.
static uint64_t lcm_lim(uint64_t a, uint64_t b, uint64_t limit) {
  if (!a || !b) return 0;
  uint64_t q = a / gcd64(a, b);
  if (q > limit / b) return 0;
  return q * b;
}

// Checks a complete candidate fosc (integer Hz) and fills the dividers.
static bool accept(uint64_t fosc, uint32_t fin, uint32_t n3, uint32_t n2_hs, uint32_t n1_hs,
                   uint32_t f1, uint32_t f2, Config& c) {
  if (fosc < FOSC_MIN || fosc > FOSC_MAX) return false;
  uint64_t scaled = fosc * n3;  // = fin * n2_hs * n2_ls
  uint64_t step = (uint64_t)fin * n2_hs;
  if (scaled % step) return false;
  uint64_t n2_ls = scaled / step;
  if (n2_ls < 2 || n2_ls > NLS_MAX || n2_ls % 2) return false;
  uint64_t d1 = (uint64_t)n1_hs * f1, d2 = (uint64_t)n1_hs * f2;
  if (fosc % d1 || fosc % d2) return false;
  uint64_t nc1 = fosc / d1, nc2 = fosc / d2;
  if (nc1 > NLS_MAX || nc2 > NLS_MAX) return false;
  if (!ls_ok((uint32_t)nc1) || !ls_ok((uint32_t)nc2)) return false;
  c.fin = fin;
  c.n3 = n3;
  c.n2_hs = n2_hs;
  c.n2_ls = (uint32_t)n2_ls;
  c.n1_hs = n1_hs;
  c.nc1_ls = (uint32_t)nc1;
  c.nc2_ls = (uint32_t)nc2;
  if (c.skew > (c.nc2_ls > 2 ? c.nc2_ls - 2 : 0)) c.skew = 0;
  return true;
}

bool find(uint32_t fin, uint32_t f1, uint32_t f2, Config& c) {
  if (fin < FIN_MIN || fin > FIN_MAX) return false;
  if (f1 < FOUT_MIN || f1 > FOUT_MAX || f2 < FOUT_MIN || f2 > FOUT_MAX) return false;

  uint32_t n3_min = (fin + F3_MAX - 1) / F3_MAX;
  uint32_t n3_max = fin / F3_MIN;
  if (n3_min < 1) n3_min = 1;
  if (n3_max > N3_MAX) n3_max = N3_MAX;

  // Highest F3 first, then the largest high speed dividers (as the vendor app).
  for (uint32_t n3 = n3_min; n3 <= n3_max; n3++) {
    const uint64_t lo = FOSC_MIN * n3, hi = FOSC_MAX * n3;  // range of fosc * n3
    for (uint32_t n2_hs = 11; n2_hs >= 4; n2_hs--) {
      // fosc * n3 must be a multiple of fin * n2_hs * 2 (N2_LS even).
      const uint64_t a = 2ull * fin * n2_hs;
      for (uint32_t n1_hs = 11; n1_hs >= 4; n1_hs--) {
        // Both NC even: fosc is a multiple of n1_hs * lcm(2 f1, 2 f2).
        uint64_t q = lcm_lim(2ull * f1, 2ull * f2, FOSC_MAX);
        if (q && q <= FOSC_MAX / n1_hs) {
          q *= n1_hs;
          uint64_t m = lcm_lim(a, q * n3, hi);
          if (m) {
            uint64_t v = (lo + m - 1) / m * m;
            if (v <= hi && accept(v / n3, fin, n3, n2_hs, n1_hs, f1, f2, c)) return true;
          }
        }
        // NC = 1 on one output (only for outputs above ~440 MHz).
        uint64_t cand[2] = {(uint64_t)n1_hs * f1, (uint64_t)n1_hs * f2};
        for (uint64_t fosc : cand)
          if (accept(fosc, fin, n3, n2_hs, n1_hs, f1, f2, c)) return true;
      }
    }
  }
  return false;
}

bool find_near(uint32_t fin, int fixed_out, uint32_t f_fixed, uint32_t f_target, Config& c,
               double& f_other, uint32_t budget) {
  if (fin < FIN_MIN || fin > FIN_MAX) return false;
  if (f_fixed < FOUT_MIN || f_fixed > FOUT_MAX) return false;
  if (f_target < FOUT_MIN || f_target > FOUT_MAX) return false;

  uint32_t n3_min = (fin + F3_MAX - 1) / F3_MAX;
  uint32_t n3_max = fin / F3_MIN;
  if (n3_min < 1) n3_min = 1;
  if (n3_max > N3_MAX) n3_max = N3_MAX;

  bool found = false;
  double best_err = 0;
  Config best = c;
  auto consider = [&](uint64_t fosc, uint32_t n3, uint32_t n2_hs, uint32_t n1_hs,
                      uint32_t nc_fixed) {
    // fosc * n3 is a multiple of 2 * fin * n2_hs here, so N2_LS is even.
    uint64_t n2_ls = fosc * n3 / ((uint64_t)fin * n2_hs);
    if (n2_ls < 2 || n2_ls > NLS_MAX) return;
    double x = (double)fosc / ((double)n1_hs * f_target);  // ideal NC of the other output
    uint64_t e = (uint64_t)(x / 2) * 2;
    uint64_t opts[3] = {1, e, e + 2};
    for (uint64_t nc : opts) {
      if (nc < 1 || nc > NLS_MAX) continue;
      double f = (double)fosc / ((double)n1_hs * nc);
      if (f < FOUT_MIN || f > FOUT_MAX) continue;
      double err = fabs(f - f_target);
      if (found && err >= best_err) continue;
      found = true;
      best_err = err;
      f_other = f;
      best.fin = fin;
      best.n3 = n3;
      best.n2_hs = n2_hs;
      best.n2_ls = (uint32_t)n2_ls;
      best.n1_hs = n1_hs;
      best.nc1_ls = fixed_out == 1 ? nc_fixed : (uint32_t)nc;
      best.nc2_ls = fixed_out == 1 ? (uint32_t)nc : nc_fixed;
    }
  };

  // Same search order as find(): highest F3 first.
  for (uint32_t n3 = n3_min; n3 <= n3_max && budget; n3++) {
    const uint64_t lo = FOSC_MIN * n3, hi = FOSC_MAX * n3;
    for (uint32_t n2_hs = 11; n2_hs >= 4 && budget; n2_hs--) {
      const uint64_t a = 2ull * fin * n2_hs;
      for (uint32_t n1_hs = 11; n1_hs >= 4 && budget; n1_hs--) {
        // NC of the fixed output even: fosc * n3 multiple of lcm(a, 2 n1_hs f n3).
        uint64_t m = lcm_lim(a, 2ull * n1_hs * f_fixed * n3, hi);
        if (m) {
          for (uint64_t v = (lo + m - 1) / m * m; v <= hi && budget; v += m, budget--) {
            if (v % n3) continue;
            uint64_t fosc = v / n3;
            uint64_t nc = fosc / ((uint64_t)n1_hs * f_fixed);
            if (nc <= NLS_MAX) consider(fosc, n3, n2_hs, n1_hs, (uint32_t)nc);
          }
        }
        // NC = 1 on the fixed output.
        uint64_t fosc = (uint64_t)n1_hs * f_fixed;
        if (fosc >= FOSC_MIN && fosc <= FOSC_MAX && (fosc * n3) % a == 0) {
          consider(fosc, n3, n2_hs, n1_hs, 1);
          budget--;
        }
        if (found && best_err == 0) break;
      }
      if (found && best_err == 0) break;
    }
    if (found && best_err == 0) break;
  }
  if (!found) return false;
  best.skew = c.skew;
  if (best.skew > (best.nc2_ls > 2 ? best.nc2_ls - 2 : 0)) best.skew = 0;
  c = best;
  return true;
}

}  // namespace gpsdo
