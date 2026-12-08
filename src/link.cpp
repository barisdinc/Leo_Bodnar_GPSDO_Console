// USB host side: Pico-PIO-USB host port + TinyUSB HID host, runs on core 1.
#include "link.h"

#include <Arduino.h>
#include <string.h>
#include <hardware/dma.h>
#include <pico/mutex.h>
#include <pico/util/queue.h>

#include "Adafruit_TinyUSB.h"
#include "pio_usb.h"

#ifndef PIN_USB_HOST_DP
#define PIN_USB_HOST_DP 0  // D- is always D+ + 1
#endif

static Adafruit_USBH_Host USBHost;
static mutex_t g_mtx;
static queue_t g_queue;
static DevState g_state;

static volatile uint8_t g_daddr = 0;     // 0 = no GPSDO
static volatile uint8_t g_idx = 0;
static volatile uint8_t g_itf = 0;
static volatile bool g_need_config = false;

// ---- core 0 API ----

void link_init() {
  mutex_init(&g_mtx);
  queue_init(&g_queue, sizeof(Request), 4);
}

DevState link_snapshot() {
  mutex_enter_blocking(&g_mtx);
  DevState s = g_state;
  mutex_exit(&g_mtx);
  return s;
}

bool link_post(const Request& r) { return queue_try_add(&g_queue, &r); }

// ---- core 1 ----

void link_usb_setup() {
  pio_usb_configuration_t cfg = PIO_USB_DEFAULT_CONFIG;
  cfg.pin_dp = PIN_USB_HOST_DP;
  // Pico W: the core brings up the CYW43 radio before setup(), and its driver
  // takes the first free PIO0 state machine and the first free DMA channels
  // (0 and 1). PIO-USB's defaults (PIO0 SM0-2, DMA 0) would then panic as
  // "already claimed". Keep the whole USB port on PIO1, which the radio never
  // reaches while PIO0 has room, and take a DMA channel nobody holds. PIO-USB
  // claims that channel itself, so release it right after picking it.
  cfg.pio_tx_num = 1;
  cfg.pio_rx_num = 1;
  int ch = dma_claim_unused_channel(true);
  dma_channel_unclaim(ch);
  cfg.tx_ch = (uint8_t)ch;
  USBHost.configure_pio_usb(1, &cfg);
  USBHost.begin(1);
}

// Blocking HID GET/SET_REPORT(feature) on the control endpoint. Must be called
// from core 1 outside of TinyUSB callbacks (TinyUSB runs tuh_task meanwhile).
static bool feature_xfer(bool get, uint8_t* buf, uint16_t len) {
  if (!g_daddr) return false;
  tusb_control_request_t req = {};
  req.bmRequestType = get ? 0xA1 : 0x21;  // class, interface, IN / OUT
  req.bRequest = get ? HID_REQ_CONTROL_GET_REPORT : HID_REQ_CONTROL_SET_REPORT;
  req.wValue = (HID_REPORT_TYPE_FEATURE << 8) | 0;  // report id 0
  req.wIndex = g_itf;
  req.wLength = len;
  tuh_xfer_t x = {};
  x.daddr = g_daddr;
  x.ep_addr = 0;
  x.setup = &req;
  x.buffer = buf;
  x.complete_cb = nullptr;  // blocking
  return tuh_control_xfer(&x) && x.result == XFER_RESULT_SUCCESS;
}

// Asks for the input (status) report on the control endpoint, once a second.
// Normally the interrupt endpoint delivers ~260 reports/s, but once after a
// reflash none arrived at all; then the status comes from here instead.
static void poll_status() {
  if (!g_daddr) return;
  uint8_t buf[64] = {};
  tusb_control_request_t req = {};
  req.bmRequestType = 0xA1;
  req.bRequest = HID_REQ_CONTROL_GET_REPORT;
  req.wValue = (HID_REPORT_TYPE_INPUT << 8) | 0;
  req.wIndex = g_itf;
  req.wLength = sizeof buf;
  tuh_xfer_t x = {};
  x.daddr = g_daddr;
  x.ep_addr = 0;
  x.setup = &req;
  x.buffer = buf;
  x.complete_cb = nullptr;
  bool ok = tuh_control_xfer(&x) && x.result == XFER_RESULT_SUCCESS;
  mutex_enter_blocking(&g_mtx);
  if (ok) {
    g_state.polls_ok++;
    memcpy(g_state.poll_bytes, buf, 4);
    gpsdo::Status st;
    if ((!g_state.have_status || millis() - g_state.status_ms > 2000) &&
        gpsdo::decode_status(buf, sizeof buf, st)) {
      g_state.st = st;
      g_state.have_status = true;
      g_state.status_ms = millis();
      g_state.polled_status = true;
    }
  } else {
    g_state.polls_fail++;
  }
  mutex_exit(&g_mtx);
}

static bool read_config(gpsdo::Config& c) {
  uint8_t buf[gpsdo::FEATURE_LEN] = {};
  if (!feature_xfer(true, buf, sizeof buf)) return false;
  return gpsdo::decode_config(buf, sizeof buf, c);
}

static bool send(uint8_t* payload) {
  bool ok = feature_xfer(false, payload, gpsdo::FEATURE_LEN);
  delay(10);
  return ok;
}

static void publish_config(const gpsdo::Config& c) {
  mutex_enter_blocking(&g_mtx);
  g_state.cfg = c;
  g_state.have_cfg = true;
  g_state.cfg_seq++;
  mutex_exit(&g_mtx);
}

static void refresh_config() {
  gpsdo::Config c;
  if (read_config(c)) publish_config(c);
}

static bool write_config(const gpsdo::Config& want) {
  gpsdo::Config cur;
  if (!read_config(cur)) return false;
  delay(10);  // the device needs a pause after a config read (see lbgpsdo)
  uint8_t p[gpsdo::FEATURE_LEN];
  bool ok = true;
  bool pll_diff = cur.fin != want.fin || cur.n3 != want.n3 || cur.n2_hs != want.n2_hs ||
                  cur.n2_ls != want.n2_ls || cur.n1_hs != want.n1_hs ||
                  cur.nc1_ls != want.nc1_ls || cur.nc2_ls != want.nc2_ls ||
                  cur.skew != want.skew || cur.bw != want.bw;
  if (pll_diff) {
    if (gpsdo::validate(want)) return false;  // never send an invalid plan
    gpsdo::encode_pll(want, p);
    ok &= send(p);
  }
  if (cur.level != want.level) {
    gpsdo::encode_level(want.level, p);
    ok &= send(p);
  }
  if (cur.out1 != want.out1 || cur.out2 != want.out2) {
    gpsdo::encode_output(want.out1, want.out2, p);
    ok &= send(p);
  }
  return ok;
}

void link_usb_loop() {
  USBHost.task();

  if (!g_daddr) return;

  if (g_need_config) {
    g_need_config = false;
    refresh_config();
  }

  static uint32_t last_poll = 0;
  if (millis() - last_poll >= 1000) {
    last_poll = millis();
    poll_status();
  }

  Request r;
  if (queue_try_remove(&g_queue, &r)) {
    bool ok = true;
    switch (r.type) {
      case REQ_READ_CONFIG:
        break;
      case REQ_WRITE_CONFIG:
        ok = write_config(r.cfg);
        break;
      case REQ_IDENTIFY: {
        uint8_t p[gpsdo::FEATURE_LEN];
        gpsdo::encode_identify(r.arg, p);
        ok = send(p);
        break;
      }
    }
    refresh_config();
    mutex_enter_blocking(&g_mtx);
    g_state.last_write_ok = ok;
    mutex_exit(&g_mtx);
  }
}

// ---- TinyUSB callbacks (core 1, inside USBHost.task) ----

extern "C" void tuh_hid_mount_cb(uint8_t daddr, uint8_t idx, uint8_t const*, uint16_t) {
  uint16_t vid = 0, pid = 0;
  tuh_vid_pid_get(daddr, &vid, &pid);
  if (vid != gpsdo::DEVICE_VID || pid != gpsdo::DEVICE_PID) return;

  tuh_itf_info_t info;
  g_itf = tuh_hid_itf_get_info(daddr, idx, &info) ? info.desc.bInterfaceNumber : 0;
  g_idx = idx;
  g_daddr = daddr;
  g_need_config = true;

  mutex_enter_blocking(&g_mtx);
  g_state = DevState();
  g_state.connected = true;
  mutex_exit(&g_mtx);

  tuh_hid_receive_report(daddr, idx);
}

extern "C" void tuh_hid_umount_cb(uint8_t daddr, uint8_t idx) {
  if (daddr != g_daddr || idx != g_idx) return;
  g_daddr = 0;
  mutex_enter_blocking(&g_mtx);
  g_state = DevState();
  mutex_exit(&g_mtx);
}

extern "C" void tuh_hid_report_received_cb(uint8_t daddr, uint8_t idx, uint8_t const* report,
                                           uint16_t len) {
  if (daddr == g_daddr && idx == g_idx) {
    gpsdo::Status s;
    // ~256 reports/s: skip this one rather than wait if core 0 holds the lock.
    if (gpsdo::decode_status(report, len, s) && mutex_try_enter(&g_mtx, nullptr)) {
      g_state.st = s;
      g_state.have_status = true;
      g_state.status_ms = millis();
      g_state.reports++;
      g_state.polled_status = false;
      if (!s.pll_lock) g_state.pll_unlock_reports++;
      mutex_exit(&g_mtx);
    }
  }
  tuh_hid_receive_report(daddr, idx);
}
