// Host-side tests for lib/gpsdo. Run: tools/host_test.sh
#include <cmath>
#include <cstdio>
#include <cstring>

#include "gpsdo.h"

using namespace gpsdo;
static int fails = 0;
#define CHECK(c)                                              \
  do {                                                        \
    if (!(c)) {                                               \
      printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c);     \
      fails++;                                                \
    }                                                         \
  } while (0)

int main() {
  // Feature report read from the user's unit (fw 1.17) with tools/gpsdo_probe.py.
  const uint8_t dump[] = {0x03, 0x00, 0x8c, 0x86, 0x47, 0x04, 0x00, 0x00, 0x07, 0xff,
                          0x01, 0x00, 0x07, 0x0b, 0x00, 0x00, 0x0b, 0x00, 0x00, 0x00,
                          0x0f, 0x32};
  Config c;
  CHECK(decode_config(dump, sizeof dump, c));
  CHECK(c.out1 && c.out2 && c.level == 0 && c.fin == 4687500 && c.n3 == 5);
  CHECK(c.n2_hs == 11 && c.n2_ls == 512 && c.n1_hs == 11 && c.nc1_ls == 12 && c.nc2_ls == 12);
  CHECK(c.bw == 15 && c.skew == 0);
  CHECK(validate(c) == nullptr);
  Plan p = plan(c);
  CHECK(p.fout1 == 40e6 && p.fout2 == 40e6 && p.fosc == 5.28e9);

  // Round trip: SET_PLL payload is the config layout shifted by one byte.
  uint8_t pll[FEATURE_LEN];
  encode_pll(c, pll);
  CHECK(pll[0] == CMD_PLL && memcmp(pll + 1, dump + 2, 19) == 0);

  Status s;
  const uint8_t st[] = {0x01, 0x0e};
  CHECK(decode_status(st, 2, s) && s.loss_count == 1 && s.sat_lock && !s.pll_lock);

  // Vendor app screenshots: {fin, n3, n2hs, n2ls, n1hs, nc1, nc2, out1, out2}
  struct Shot { uint32_t fin, n3, n2hs, n2ls, n1hs, nc1, nc2, f1, f2; } shots[] = {
      {2560000, 3, 11, 540, 11, 32, 48, 14400000, 9600000},
      {4687500, 5, 11, 512, 11, 4, 48, 120000000, 10000000},
      {4687500, 5, 11, 512, 11, 48, 5000, 10000000, 96000},
      {4000000, 2, 11, 240, 11, 20, 48, 24000000, 10000000},
      {4000000, 11, 11, 1296, 9, 24, 576, 24000000, 1000000},
  };
  for (auto& t : shots) {
    Config v;
    v.fin = t.fin; v.n3 = t.n3; v.n2_hs = t.n2hs; v.n2_ls = t.n2ls;
    v.n1_hs = t.n1hs; v.nc1_ls = t.nc1; v.nc2_ls = t.nc2;
    CHECK(validate(v) == nullptr);
    Plan q = plan(v);
    CHECK(std::fabs(q.fout1 - t.f1) < 1e-3 && std::fabs(q.fout2 - t.f2) < 1e-3);
  }

  // find(): must hit both outputs exactly and pass validation.
  struct Req { uint32_t fin, f1, f2; bool ok; } reqs[] = {
      {2560000, 14400000, 9600000, true}, {4687500, 120000000, 10000000, true},
      {4687500, 10000000, 96000, true},   {4000000, 24000000, 10000000, true},
      {4000000, 24000000, 1000000, true}, {4687500, 40000000, 40000000, true},
      {4687500, 10000000, 10000000, true}, {4000000, 25000000, 10000000, true},
      {4000000, 800000000, 10000000, true}, {4000000, 450, 1000, true},
      {4687500, 10000001, 10000000, false}, {4000000, 900000000, 10000000, false},
  };
  for (auto& r : reqs) {
    Config f;
    bool ok = find(r.fin, r.f1, r.f2, f);
    if (ok != r.ok) {
      printf("FAIL find(%u, %u, %u) returned %d\n", r.fin, r.f1, r.f2, ok);
      fails++;
      continue;
    }
    if (!ok) continue;
    const char* e = validate(f);
    Plan q = plan(f);
    uint64_t fosc_n3 = (uint64_t)f.fin * f.n2_hs * f.n2_ls;
    bool exact = fosc_n3 % f.n3 == 0 &&
                 (fosc_n3 / f.n3) == (uint64_t)r.f1 * f.n1_hs * f.nc1_ls &&
                 (fosc_n3 / f.n3) == (uint64_t)r.f2 * f.n1_hs * f.nc2_ls;
    printf("find %9u -> %9u / %9u : N3=%u N2=%ux%u N1=%u NC1=%u NC2=%u F3=%.0f Fosc=%.4f GHz %s\n",
           r.fin, r.f1, r.f2, f.n3, f.n2_hs, f.n2_ls, f.n1_hs, f.nc1_ls, f.nc2_ls, q.f3,
           q.fosc / 1e9, e ? e : "ok");
    CHECK(e == nullptr);
    CHECK(exact);
  }

  // find_near(): fixed output exact, other output as close as possible.
  struct NearCase { uint32_t fin; int fixed; uint32_t f_fixed, f_target; };
  const NearCase near[] = {
      {4687500, 1, 40000000, 144000000}, {4687500, 2, 144000000, 40000000},
      {4687500, 1, 10000000, 144000000}, {4687500, 2, 123450000, 50000000},
      {4687500, 1, 1000, 700000000},     {4687500, 1, 50000000, 80000000},
  };
  for (const NearCase& r : near) {
    Config f;
    double other = 0;
    bool ok = find_near(r.fin, r.fixed, r.f_fixed, r.f_target, f, other);
    CHECK(ok);
    if (!ok) continue;
    const char* why = validate(f);
    CHECK(why == nullptr);
    Plan p = plan(f);
    double fixed = r.fixed == 1 ? p.fout1 : p.fout2, oth = r.fixed == 1 ? p.fout2 : p.fout1;
    CHECK(std::fabs(fixed - r.f_fixed) < 1e-3);
    CHECK(std::fabs(oth - other) < 1e-3);
    printf("near OUT%d=%9u, target %9u -> %.3f (err %.3f Hz) N3=%u N2=%ux%u N1=%u NC1=%u NC2=%u %s\n",
           r.fixed, r.f_fixed, r.f_target, other, other - r.f_target, f.n3, f.n2_hs, f.n2_ls,
           f.n1_hs, f.nc1_ls, f.nc2_ls, why ? why : "ok");
  }
  printf(fails ? "%d FAILED\n" : "all tests passed\n", fails);
  return fails != 0;
}
