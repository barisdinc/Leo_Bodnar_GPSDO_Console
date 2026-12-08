#!/usr/bin/env python3
"""Send single-character commands to the ZLG7289 diag firmware and print replies.

Usage: zlg_cli.py [-p /dev/ttyUSB0] [-w seconds_per_cmd] CMDS
  e.g. zlg_cli.py p k t     (pin check, read key, segment test)
Opening the port resets the Arduino; the boot banner is printed first.
"""
import argparse, time
import serial

ap = argparse.ArgumentParser()
ap.add_argument("-p", "--port", default="/dev/ttyUSB0")
ap.add_argument("-w", "--wait", type=float, default=1.0)
ap.add_argument("cmds", nargs="*")
a = ap.parse_args()

s = serial.Serial(a.port, 115200, timeout=0.1)
t0 = time.time()

def drain(sec):
    end = time.time() + sec
    buf = b""
    while time.time() < end:
        buf += s.read(512)
    for line in buf.decode(errors="replace").splitlines():
        print(f"[{time.time()-t0:6.2f}] {line}")

drain(2.5)  # boot banner + automatic pin check
for c in a.cmds:
    print(f">>> {c}")
    s.write(c.encode())
    drain(16 if c == "K" else 32 if c == "M" else a.wait)
