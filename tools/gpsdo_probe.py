#!/usr/bin/env python3
"""Leo Bodnar GPS Reference Clock (1dd2:2210) - read-only protocol probe.

Dependency-free (uses Linux hidraw directly). Prints the 60-byte feature
report (configuration) once, then dumps every 64-byte input report
(status) so we can see which bytes change over time.

Usage:  python3 gpsdo_probe.py [/dev/hidrawN] [seconds]
"""
import fcntl, glob, os, select, struct, sys, time

VID, PID = 0x1DD2, 0x2210


def find_dev():
    for h in sorted(glob.glob("/sys/class/hidraw/hidraw*")):
        with open(h + "/device/uevent") as f:
            if "HID_ID=0003:%08X:%08X" % (VID, PID) in f.read():
                return "/dev/" + os.path.basename(h)
    sys.exit("GPSDO not found")


def HIDIOCGFEATURE(n):  # _IOC(READ|WRITE, 'H', 0x07, n)
    return (3 << 30) | (n << 16) | (ord("H") << 8) | 0x07


def u24(b, o):
    return b[o] | b[o + 1] << 8 | b[o + 2] << 16


def main():
    dev = sys.argv[1] if len(sys.argv) > 1 else find_dev()
    secs = float(sys.argv[2]) if len(sys.argv) > 2 else 10
    fd = os.open(dev, os.O_RDWR)

    buf = bytearray(61)  # [report id 0] + 60 bytes
    fcntl.ioctl(fd, HIDIOCGFEATURE(len(buf)), buf)
    c = buf[1:]
    print("FEATURE:", c.hex(" "))
    fin = u24(c, 2); n3 = u24(c, 5) + 1; n2hs = c[8] + 4; n2ls = u24(c, 9) + 1
    n1hs = c[12] + 4; nc1 = u24(c, 13) + 1; nc2 = u24(c, 16) + 1
    f3 = fin / n3; fosc = f3 * n2hs * n2ls
    print(f"  out1={'ON' if c[0]&1 else 'off'} out2={'ON' if c[0]&2 else 'off'} "
          f"level={[8,16,24,32][c[1]&3]}mA fin={fin} N3={n3} N2={n2hs}x{n2ls} "
          f"N1={n1hs} NC1={nc1} NC2={nc2} skew={c[19]} bw={c[20]}")
    print(f"  fosc={fosc/1e9:.6f} GHz  OUT1={fosc/n1hs/nc1:.3f} Hz  OUT2={fosc/n1hs/nc2:.3f} Hz")

    end = time.time() + secs
    last = None
    while time.time() < end:
        r, _, _ = select.select([fd], [], [], 1.0)
        if not r:
            continue
        s = os.read(fd, 64)
        sat = "LOCK" if not s[1] & 1 else "unlock"
        pll = "LOCK" if not s[1] & 2 else "unlock"
        mark = "" if s == last else "  <- changed"
        print(f"{time.strftime('%H:%M:%S')} loss={s[0]} SAT={sat} PLL={pll} | {s.hex(' ')}{mark}")
        last = s
    os.close(fd)


if __name__ == "__main__":
    main()
