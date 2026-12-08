// Wi-Fi: joins the saved network at boot, otherwise opens its own access point.
// The page at /wifi (port 80) scans, sets or forgets the network. Core 0 only.
#pragma once
#include <IPAddress.h>
#include <WebServer.h>

enum NetMode { NET_STA, NET_AP };

// Blocks while connecting (up to ~20 s) and shows progress on the panel.
void net_start();
NetMode net_mode();
IPAddress net_ip();
bool net_connected();  // station: joined the network; access point: always
void net_loop();  // serves the web pages; call from loop()
// The web server (port 80). The Wi-Fi page is at /wifi; other modules add theirs.
WebServer& net_server();
