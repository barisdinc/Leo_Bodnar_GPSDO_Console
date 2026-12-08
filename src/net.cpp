#include "net.h"

#include <Arduino.h>
#include <EEPROM.h>
#include <WebServer.h>
#include <WiFi.h>
#include <pico/cyw43_arch.h>
#include <string.h>

#include <algorithm>
#include <vector>

#include "panel.h"
#include "settings.h"

namespace {

constexpr const char* AP_SSID = "TA-GPS";
constexpr const char* AP_PASS = "TA-GPS12";
constexpr const char* HOSTNAME = "ta-gps";
constexpr uint32_t CONNECT_TIMEOUT_MS = 20000;

constexpr uint32_t WIFI_MAGIC = 0x57494649;  // "WIFI"
struct WifiCreds {
  uint32_t magic;
  char ssid[33];  // 32 + NUL
  char pass[65];  // 64 + NUL
};

WebServer server(80);

// Networks seen by the last scan, strongest first, one entry per name.
struct Seen {
  String ssid;
  int32_t rssi;
  bool open;
};
std::vector<Seen> networks;
bool scanned = false, scan_failed = false;
NetMode mode = NET_AP;
WifiCreds creds;

bool load_creds() {
  EEPROM.get(EE_WIFI, creds);
  creds.ssid[32] = creds.pass[64] = 0;
  return creds.magic == WIFI_MAGIC && creds.ssid[0];
}

void save_creds(const String& ssid, const String& pass) {
  memset(&creds, 0, sizeof(creds));
  creds.magic = ssid.length() ? WIFI_MAGIC : 0;
  strncpy(creds.ssid, ssid.c_str(), 32);
  strncpy(creds.pass, pass.c_str(), 64);
  EEPROM.put(EE_WIFI, creds);
  EEPROM.commit();
}

bool try_station() {
  Serial.printf("wifi: joining \"%s\" (password %u chars)\n", creds.ssid,
                (unsigned)strlen(creds.pass));
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(HOSTNAME);
  int rc = WiFi.beginNoBlock(creds.ssid, creds.pass);
  Serial.printf("wifi: beginNoBlock -> %d\n", rc);
  uint32_t t0 = millis(), last = 0;
  bool dot = false;
  int prev_status = -1;
  uint32_t prev_join = 0xFFFFFFFF;
  while (millis() - t0 < CONNECT_TIMEOUT_MS) {
    int st = WiFi.status();
    // Join state bits (cyw43_ctrl.c): 0x0200 auth, 0x0400 link, 0x0800 keyed
    // (WPA handshake done, i.e. password accepted); 0x0e01 = fully joined.
    uint32_t join = cyw43_state.wifi_join_state;
    if (st != prev_status || join != prev_join) {
      Serial.printf("wifi: %5lu ms status %d, join %04lx, tcpip link %d, ip %s\n",
                    (unsigned long)(millis() - t0), st, (unsigned long)join,
                    cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA),
                    WiFi.localIP().toString().c_str());
      prev_status = st;
      prev_join = join;
    }
    if (st == WL_CONNECTED && WiFi.localIP() != IPAddress(0, 0, 0, 0)) {
      Serial.printf("wifi: connected, ip %s\n", WiFi.localIP().toString().c_str());
      return true;
    }
    if (millis() - last >= 500) {  // blinking dot: still trying
      last = millis();
      dot = !dot;
      panel_text(dot ? "COnnECt." : "COnnECt");
    }
    panel_tick();
    delay(10);
  }
  Serial.printf("wifi: gave up after %lu ms, status %d, join %04lx, tcpip link %d, ip %s\n",
                (unsigned long)CONNECT_TIMEOUT_MS, WiFi.status(),
                (unsigned long)cyw43_state.wifi_join_state,
                cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA),
                WiFi.localIP().toString().c_str());
  WiFi.disconnect();
  return false;
}

// Blocks for a few seconds. In access point mode the radio leaves the AP
// channel meanwhile, so connected phones may stall briefly.
void scan() {
  int n = WiFi.scanNetworks();
  scanned = true;
  scan_failed = n < 0;
  networks.clear();
  for (int i = 0; i < n; i++) {
    String ssid = WiFi.SSID(i);
    if (ssid.isEmpty()) continue;  // hidden network
    int32_t rssi = WiFi.RSSI(i);
    bool open = WiFi.encryptionType(i) == ENC_TYPE_NONE;
    auto it = std::find_if(networks.begin(), networks.end(),
                           [&](const Seen& s) { return s.ssid == ssid; });
    if (it == networks.end())
      networks.push_back({ssid, rssi, open});
    else if (rssi > it->rssi)
      *it = {ssid, rssi, open};
  }
  std::sort(networks.begin(), networks.end(),
            [](const Seen& a, const Seen& b) { return a.rssi > b.rssi; });
  WiFi.scanDelete();
  Serial.printf("wifi scan: %d results, %u networks\n", n, (unsigned)networks.size());
  for (const Seen& n : networks)
    Serial.printf("  %4ld dBm %s %s\n", (long)n.rssi, n.open ? "open  " : "secure", n.ssid.c_str());
}

const char* bars(int32_t rssi) {
  if (rssi >= -55) return "▂▄▆█";
  if (rssi >= -67) return "▂▄▆";
  if (rssi >= -78) return "▂▄";
  return "▂";
}

void start_ap() {
  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_SSID, AP_PASS);
}

String html_escape(const String& s) {
  String o;
  for (char c : s) {
    switch (c) {
      case '&': o += "&amp;"; break;
      case '<': o += "&lt;"; break;
      case '>': o += "&gt;"; break;
      case '"': o += "&quot;"; break;
      default: o += c;
    }
  }
  return o;
}

// Wi-Fi pages use the shared stylesheet /s.css (src/web.cpp).
void send_page(const String& body) {
  server.send(200, "text/html; charset=utf-8",
              "<!DOCTYPE html><html lang=tr><head><meta charset=utf-8>"
              "<meta name=viewport content='width=device-width,initial-scale=1'>"
              "<title>TA-GPS Wi-Fi</title><link rel=stylesheet href=/s.css></head><body>"
              "<header><div class=logo>G</div><div class=brand>TA-GPS GPSDO<small>Wi-Fi ayarları</small></div>"
              "<nav><a href=/>Panel</a><a class=cur href=/wifi>Wi-Fi</a><a href=/update>Firmware</a></nav></header>"
              "<main>" +
                  body + "</main></body></html>");
}

void reboot_soon() {
  delay(500);  // let the response go out
  rp2040.reboot();
}

void handle_root() {
  String b;
  if (mode == NET_STA)
    b += "<section class=card><h3>Bağlantı</h3><div class=lamps><div class=lamp><span class='led on'></span>Bağlı ağ&nbsp;<b>" +
         html_escape(creds.ssid) + "</b></div><div class=lamp>IP&nbsp;<b class=mono>" + WiFi.localIP().toString() +
         "</b></div></div></section>";
  else
    b += "<section class=card><h3>Bağlantı</h3><div class=lamps><div class=lamp><span class='led off'></span>Erişim noktası modu&nbsp;<b>" +
         String(AP_SSID) + "</b></div><div class=lamp>IP&nbsp;<b class=mono>" + WiFi.softAPIP().toString() +
         "</b></div></div></section>";
  if (!scanned) scan();
  b += "<section class='card half'><h3>Çevredeki ağlar</h3>";
  if (scan_failed)
    b += "<p>Tarama başarısız oldu.</p>";
  else if (networks.empty())
    b += "<p>Ağ bulunamadı.</p>";
  for (const Seen& n : networks) {
    b += "<div class=n data-s=\"" + html_escape(n.ssid) + "\" onclick=pick(this)>" +
         html_escape(n.ssid) + "<span>" + bars(n.rssi) + " " + String(n.rssi) + " dBm" +
         (n.open ? " açık" : " 🔒") + "</span></div>";
  }
  b += "<form method=post action=/scan><div class=row><button>Yeniden tara</button></div></form></section>"
       "<section class='card half'><h3>Bağlan</h3>"
       "<form method=post action=/save>"
       "<label class=f>Ağ adı (SSID): listeden seç ya da yaz</label><input id=s name=ssid maxlength=32 value=\"" +
       html_escape(load_creds() ? creds.ssid : "") +
       "\"><p></p><label class=f>Şifre (açık ağda boş bırak)</label><input id=p name=pass type=password maxlength=64>"
       "<div class=row><button class=pri>Kaydet ve yeniden başlat</button></div></form>"
       "<form method=post action=/forget><div class=row><button>Kayıtlı ağı sil</button>"
       "<span class=dim>Cihaz erişim noktası moduna döner.</span></div></form></section>"
       "<script>function pick(e){s.value=e.dataset.s;p.value='';p.focus()}</script>";
  send_page(b);
}

void handle_scan() {
  scan();
  server.sendHeader("Location", "/wifi");
  server.send(303);
}

void handle_save() {
  String ssid = server.arg("ssid");
  ssid.trim();
  if (ssid.isEmpty() || ssid.length() > 32 || server.arg("pass").length() > 64) {
    send_page("<section class=card><h3>Hata</h3><p class=bad>Geçersiz ağ adı veya şifre.</p><p><a href=/wifi>Geri</a></p></section>");
    return;
  }
  save_creds(ssid, server.arg("pass"));
  send_page("<section class=card><h3>Kaydedildi</h3><p>Cihaz yeniden başlıyor ve <b>" + html_escape(ssid) +
            "</b> ağına bağlanmayı deneyecek. Aldığı IP adresi panelde görünür.</p></section>");
  reboot_soon();
}

void handle_forget() {
  save_creds("", "");
  send_page("<section class=card><h3>Silindi</h3><p>Kayıtlı ağ silindi. Cihaz yeniden başlıyor ve <b>" + String(AP_SSID) +
            "</b> erişim noktasını açacak.</p></section>");
  reboot_soon();
}

}  // namespace

void net_start() {
  EEPROM.begin(EEPROM_SIZE);
  bool have = load_creds();
  Serial.printf("wifi: saved network: %s\n", have ? creds.ssid : "(none)");
  if (have && try_station()) {
    mode = NET_STA;
  } else {
    panel_text("SCAn");
    scan();  // before the AP starts, so the first page needs no rescan
    start_ap();
    mode = NET_AP;
  }
  server.on("/wifi", HTTP_GET, handle_root);
  server.on("/save", HTTP_POST, handle_save);
  server.on("/forget", HTTP_POST, handle_forget);
  server.on("/scan", HTTP_POST, handle_scan);
  server.begin();
}

NetMode net_mode() { return mode; }

bool net_connected() { return mode == NET_AP || WiFi.status() == WL_CONNECTED; }

IPAddress net_ip() { return mode == NET_STA ? WiFi.localIP() : WiFi.softAPIP(); }

void net_loop() { server.handleClient(); }

WebServer& net_server() { return server; }
