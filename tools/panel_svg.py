#!/usr/bin/env python3
"""Draws example front panel views (docs/img/panel-*.svg).

The characters are rendered with the same segment table as the firmware:
it is read from src/panel.cpp, so the pictures match what the panel shows.

    python3 tools/panel_svg.py
"""
import html
import os
import re

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "docs", "img")

SEG_DP = 0x80
# Segment bits (ZLG7289A raw mode): A 0x40, B 0x20, C 0x10, D 0x08, E 0x04, F 0x02, G 0x01


def load_glyphs():
    src = open(os.path.join(ROOT, "src", "panel.cpp"), encoding="utf-8").read()
    glyphs = {}
    for line in src.splitlines():
        m = re.search(r"((?:case '.':\s*)+)return (0x[0-9A-Fa-f]+);", line)
        if not m:
            continue
        for ch in re.findall(r"case '(.)':", m.group(1)):
            glyphs[ch] = int(m.group(2), 16)
    return glyphs


GLYPHS = load_glyphs()


def render(text):
    """Text -> list of 8-bit cells, like render() in src/panel.cpp."""
    cells = []
    for ch in text:
        if ch == ".":
            if not cells:
                cells.append(0)
            cells[-1] |= SEG_DP
        elif ch in "Mm":
            cells += [0x76, 0x70]
        elif ch in "Ww":
            cells += [0x3E, 0x18]
        else:
            cells.append(GLYPHS.get(ch, 0))
    return cells


# Segment polygons in a 60 x 100 digit box (slightly slanted look not needed).
W, H, T = 60, 100, 9  # digit width, height, segment thickness


def hseg(x, y, l):
    return [(x, y), (x + T / 2, y - T / 2), (x + l - T / 2, y - T / 2), (x + l, y),
            (x + l - T / 2, y + T / 2), (x + T / 2, y + T / 2)]


def vseg(x, y, l):
    return [(x, y), (x + T / 2, y + T / 2), (x + T / 2, y + l - T / 2), (x, y + l),
            (x - T / 2, y + l - T / 2), (x - T / 2, y + T / 2)]


def segments(ox, oy):
    x0, x1 = ox + 8, ox + W - 8
    y0, ym, y1 = oy + 8, oy + H / 2, oy + H - 8
    return {
        0x40: hseg(x0, y0, x1 - x0),          # A
        0x20: vseg(x1, y0, ym - y0),          # B
        0x10: vseg(x1, ym, y1 - ym),          # C
        0x08: hseg(x0, y1, x1 - x0),          # D
        0x04: vseg(x0, ym, y1 - ym),          # E
        0x02: vseg(x0, y0, ym - y0),          # F
        0x01: hseg(x0, ym, x1 - x0),          # G
    }


ON, OFF, BLINK = "#ff2a1a", "#2a100e", "#ffb020"


def panel_svg(cells, blink=(), leds=(True, True, True, True), caption=""):
    cells = (cells + [0] * 8)[:8]
    pitch, pad = 72, 24
    width = pad * 2 + pitch * 8
    height = 190 if caption else 160
    out = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{width}" height="{height}" '
           f'viewBox="0 0 {width} {height}" font-family="sans-serif">',
           f'<rect width="{width}" height="{height}" rx="10" fill="#151515"/>',
           f'<rect x="{pad - 8}" y="14" width="{pitch * 8 + 8}" height="{H + 16}" rx="4" fill="#0b0b0b"/>']
    for i, c in enumerate(cells):
        ox, oy = pad + i * pitch, 22
        lit_col = BLINK if i in blink else ON
        for bit, pts in segments(ox, oy).items():
            col = lit_col if c & bit else OFF
            p = " ".join(f"{x:.1f},{y:.1f}" for x, y in pts)
            out.append(f'<polygon points="{p}" fill="{col}"/>')
        col = lit_col if c & SEG_DP else OFF
        out.append(f'<circle cx="{ox + W + 2}" cy="{oy + H - 8}" r="5" fill="{col}"/>')
    names = ["GPS", "PLL", "Güç", "Wi-Fi"]
    for i, on in enumerate(leds):
        cx = pad + 20 + i * 110
        out.append(f'<circle cx="{cx}" cy="148" r="7" fill="{"#30e040" if on else "#173a1a"}"/>')
        out.append(f'<text x="{cx + 14}" y="153" font-size="14" fill="#aaa">{names[i]}</text>')
    if caption:
        out.append(f'<text x="{pad}" y="180" font-size="15" fill="#ddd">{html.escape(caption)}</text>')
    out.append("</svg>")
    return "\n".join(out)


def edit_text(letter, hz, win=0):
    """Edit mode text: letter + 7 of the 9 digits (100 MHz .. 1 Hz)."""
    d = "%3d%06d" % (hz // 1000000 % 1000, hz % 1000000)
    s = letter
    for i in range(win, win + 7):
        s += d[i]
        if i == 2:
            s += "."
    return s


EXAMPLES = [
    ("boot", "OH2UDS/T", (), "Açılış: OH2UDS/TA7W GPSDO kayarak geçer", "Boot: OH2UDS/TA7W GPSDO scrolls past"),
    ("view-a", "A. 40.0000", (), "Normal: OUT1 = 40 MHz (A. = çıkış açık, PLL kilitli)", "Normal: OUT1 = 40 MHz (A. = output on, PLL locked)"),
    ("view-b", "b.140.0000", (), "Normal: OUT2 = 140 MHz (04 ile A <-> b)", "Normal: OUT2 = 140 MHz (key 04 toggles A <-> b)"),
    ("view-ip", "IP 192.16", (), "IP sayfası (kayarak): IP 192.168.50.251", "IP page (scrolling): IP 192.168.50.251"),
    ("view-ap", "AP 192.16", (), "Erişim noktası modunda: AP 192.168.4.1", "In access point mode: AP 192.168.4.1"),
    ("view-level", "I 16 mA", (), "Akım sayfası: çıkış seviyesi 16 mA", "Current page: output drive 16 mA"),
    ("edit", edit_text("A", 40123456), (3,), "Ayar: 1 MHz hanesi yanıp söner (40.1234 MHz; 02 sağa, 05 sola)", "Edit: the 1 MHz digit blinks (40.1234 MHz; 02 right, 05 left)"),
    ("edit-scroll", edit_text("A", 40123456, 2), (7,), "Ayar: sağ uca gelince sayı kayar (40.123456 MHz, 1 Hz hanesi)", "Edit: past the right end the number shifts (40.123456 MHz, 1 Hz digit)"),
    ("edit-both", edit_text("b", 100000000), (3,), "Çift tık: harf A/b değişir, değer iki çıkışa yazılır", "Double click: letter alternates A/b, value goes to both outputs"),
    ("suggest", "b146.6666", (0, 1, 2, 3, 4, 5, 6, 7), "Öneri: diğer çıkışın en yakın frekansı 5 sn yanıp söner, 06 = kabul", "Offer: nearest frequency of the other output blinks 5 s, 06 = accept"),
    ("done", "A.1.4.4.0.0.0.0.", (), "Yazıldı: bütün noktalar 3 kez yanıp söner", "Written: every decimal point blinks 3 times"),
    ("level-edit", "I 24 mA", (2, 3), "Akım ayarı: encoder 8/16/24/32 mA, 06 = yaz", "Current edit: encoder 8/16/24/32 mA, 06 = write"),
    ("err", "Err", (), "Hata: üretilemeyen frekans ya da öneri kabul edilmedi", "Error: frequency not possible, or offer not accepted"),
    ("ap-mode", "AP MODE", (), "Kayıtlı ağa bağlanamadı: TA-GPS erişim noktası açık", "Saved network not reachable: TA-GPS access point is on"),
    ("no-usb", "nO USb", (), "GPSDO takılı değil", "GPSDO not plugged in"),
]


def main():
    os.makedirs(OUT, exist_ok=True)
    for name, text, blink, caption, caption_en in EXAMPLES:
        leds = (True, True, True, True)
        if name == "no-usb":
            leds = (False, False, True, True)
        if name in ("ap-mode", "view-ap"):
            leds = (True, True, True, False)  # LED5 blinks in AP mode (shown off)
        # Turkish captions: panel-<name>.svg, English: panel-<name>.en.svg
        for suffix, cap in (("", caption), (".en", caption_en)):
            svg = panel_svg(render(text), blink, leds, cap)
            fn = f"panel-{name}{suffix}.svg"
            with open(os.path.join(OUT, fn), "w", encoding="utf-8") as f:
                f.write(svg)
            print(fn)


if __name__ == "__main__":
    main()
