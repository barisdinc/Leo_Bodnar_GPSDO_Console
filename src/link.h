// Bridge between the USB host (core 1) and the UI (core 0).
#pragma once
#include "gpsdo.h"

struct DevState {
  bool connected = false;  // GPSDO enumerated on the host port
  bool have_cfg = false;
  bool have_status = false;
  gpsdo::Config cfg;
  gpsdo::Status st;
  uint32_t status_ms = 0;  // millis() of the last status report
  uint32_t reports = 0;          // status reports received (diagnostics)
  uint32_t pll_unlock_reports = 0;  // ... of which said PLL unlocked
  uint32_t polls_ok = 0, polls_fail = 0;  // GET_REPORT(input) attempts (diagnostics)
  uint8_t poll_bytes[4] = {};            // first bytes of the last polled report
  bool polled_status = false;  // st came from GET_REPORT, interrupt reports stalled
  uint32_t cfg_seq = 0;    // increments on every successful config read
  bool last_write_ok = true;
};

enum RequestType : uint8_t {
  REQ_READ_CONFIG,
  REQ_WRITE_CONFIG,  // writes only the parts of `cfg` that differ from the device
  REQ_IDENTIFY,      // arg = output bits, 0 = stop
};

struct Request {
  RequestType type;
  uint8_t arg;
  gpsdo::Config cfg;
};

// Core 0 side.
void link_init();  // call once from setup() before core 1 starts using it
DevState link_snapshot();
bool link_post(const Request& r);

// Core 1 side.
void link_usb_setup();
void link_usb_loop();
