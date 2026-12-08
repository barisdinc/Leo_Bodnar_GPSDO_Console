// GPSDO control page at / and its JSON API at /api/*, on the net.cpp server.
// Same functions as the vendor app (GPSClockConfig V9.12): status, outputs,
// drive level, identify, frequency planner (Find) and every PLL divider.
#pragma once

void web_setup();  // after net_start()
