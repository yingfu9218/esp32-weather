#!/usr/bin/env python3
"""Generate clean icon PNGs for design.pen pages 5 (设置页) and 6 (WiFi设置页),
matching assets/preview_page_5.png and preview_page_6.png.

Approach: draw each glyph supersampled (SS), then downsample with LANCZOS for
crisp anti-aliased edges. All icons have transparent backgrounds.
Per project requirement, logos/icons/complex-gradients are imported as IMAGES.
"""
import math
from PIL import Image, ImageDraw

OUT = "assets"
SS = 8  # supersample factor

WHITE = (252, 253, 255, 255)
STEEL = (170, 184, 202, 255)          # lock / gray glyphs
SIGNAL = (244, 248, 252, 255)

# blue badge gradient (sampled from preview): light top -> dark bottom
BLUE_TOP = (17, 112, 236)
BLUE_BOT = (2, 52, 150)
# connected badge (page 6) slightly more saturated, radial-ish
CONN_CENTER = (30, 120, 240)
CONN_EDGE = (3, 56, 168)


def canvas(w, h):
    img = Image.new("RGBA", (w * SS, h * SS), (0, 0, 0, 0))
    return img, ImageDraw.Draw(img)


def save(img, name, w, h):
    img.resize((w, h), Image.LANCZOS).save(f"{OUT}/{name}")
    print("wrote", name, f"{w}x{h}")


# ---------- gradient circle badges ----------
def linear_blue_circle(D, c_top, c_bot):
    """DxD (already supersampled) blue vertical-gradient disc, transparent outside."""
    img = Image.new("RGBA", (D, D), (0, 0, 0, 0))
    px = img.load()
    cx = cy = D / 2.0
    r = D / 2.0
    for y in range(D):
        t = y / (D - 1)
        col = tuple(int(c_top[i] + (c_bot[i] - c_top[i]) * t) for i in range(3))
        for x in range(D):
            if (x - cx) ** 2 + (y - cy) ** 2 <= r * r:
                px[x, y] = col + (255,)
    # soft highlight near top-center for depth
    return img


def radial_blue_circle(D, c_center, c_edge):
    img = Image.new("RGBA", (D, D), (0, 0, 0, 0))
    px = img.load()
    cx = cy = D / 2.0
    r = D / 2.0
    # highlight offset slightly up-left like the preview
    hx, hy = D * 0.42, D * 0.40
    for y in range(D):
        for x in range(D):
            if (x - cx) ** 2 + (y - cy) ** 2 <= r * r:
                d = math.hypot(x - hx, y - hy) / (r * 1.15)
                d = max(0.0, min(1.0, d))
                col = tuple(int(c_center[i] + (c_edge[i] - c_center[i]) * d) for i in range(3))
                px[x, y] = col + (255,)
    return img


# ---------- glyphs (draw white onto an existing badge image, in SS space) ----------
def glyph_wifi(d, W, cx, cyb, scale=1.0, col=WHITE):
    """wifi fan: 3 arcs + dot. cyb = dot baseline y."""
    stroke = int(W * 0.072 * SS * scale)
    for rr in (0.30, 0.20, 0.105):
        r = W * rr * SS * scale
        d.arc([cx - r, cyb - r, cx + r, cyb + r], 218, 322, fill=col, width=stroke)
    dot = W * 0.052 * SS * scale
    d.ellipse([cx - dot, cyb - dot, cx + dot, cyb + dot], fill=col)


def glyph_sun(d, W, cx, cy, col=WHITE):
    rc = W * 0.155 * SS
    d.ellipse([cx - rc, cy - rc, cx + rc, cy + rc], fill=col)
    stroke = int(W * 0.058 * SS)
    r0 = W * 0.245 * SS
    r1 = W * 0.355 * SS
    for k in range(8):
        a = math.radians(k * 45)
        x0, y0 = cx + r0 * math.cos(a), cy + r0 * math.sin(a)
        x1, y1 = cx + r1 * math.cos(a), cy + r1 * math.sin(a)
        d.line([x0, y0, x1, y1], fill=col, width=stroke)


def glyph_monitor(d, W, cx, cy, col=WHITE):
    stroke = int(W * 0.060 * SS)
    left, right = cx - W * 0.28 * SS, cx + W * 0.28 * SS
    top, bot = cy - W * 0.22 * SS, cy + W * 0.12 * SS
    rad = W * 0.05 * SS
    d.rounded_rectangle([left, top, right, bot], radius=rad, outline=col, width=stroke)
    # neck
    d.line([cx, bot, cx, bot + W * 0.10 * SS], fill=col, width=stroke)
    # base
    bw = W * 0.13 * SS
    by = bot + W * 0.12 * SS
    d.line([cx - bw, by, cx + bw, by], fill=col, width=int(stroke * 1.1))


def glyph_info(d, W, cx, cy, col=WHITE):
    stroke = int(W * 0.058 * SS)
    r = W * 0.30 * SS
    d.ellipse([cx - r, cy - r, cx + r, cy + r], outline=col, width=stroke)
    dot = W * 0.045 * SS
    dy = cy - W * 0.155 * SS
    d.ellipse([cx - dot, dy - dot, cx + dot, dy + dot], fill=col)
    bw = W * 0.040 * SS
    d.rounded_rectangle([cx - bw, cy - W * 0.04 * SS, cx + bw, cy + W * 0.20 * SS],
                        radius=bw, fill=col)


def make_settings_badge(name, glyph):
    W = 38
    D = W * SS
    badge = linear_blue_circle(D, BLUE_TOP, BLUE_BOT)
    d = ImageDraw.Draw(badge)
    glyph(d, W, D / 2.0)
    save(badge, name, 152, 152)


# wrappers positioning each glyph within the badge
def _wifi(d, W, c):
    glyph_wifi(d, W, c, c + W * 0.20 * SS, scale=1.05)

def _sun(d, W, c):
    glyph_sun(d, W, c, c)

def _monitor(d, W, c):
    glyph_monitor(d, W, c, c)

def _info(d, W, c):
    glyph_info(d, W, c, c)


# ---------- page 6 ----------
def make_wifi_small():
    """white wifi glyph, transparent bg (list rows)."""
    W = 32
    img, d = canvas(W, W)
    cx = W * SS / 2.0
    cyb = W * 0.70 * SS
    glyph_wifi(d, W, cx, cyb, scale=1.18)
    save(img, "icon_wifi_small.png", 64, 64)


def make_wifi_connected():
    """blue radial circle + white wifi (connected badge)."""
    W = 38
    D = W * SS
    badge = radial_blue_circle(D, CONN_CENTER, CONN_EDGE)
    d = ImageDraw.Draw(badge)
    cx = D / 2.0
    cyb = D * 0.62
    glyph_wifi(d, W, cx, cyb, scale=1.02)
    save(badge, "icon_wifi_connected.png", 152, 152)


def make_lock():
    """closed steel-gray padlock."""
    W, H = 26, 30
    img, d = canvas(W, H)
    sx, sy = W * SS, H * SS
    bw = int(W * 0.085 * SS)  # shackle stroke
    # body
    bl, br = sx * 0.20, sx * 0.80
    bt, bb = sy * 0.42, sy * 0.92
    d.rounded_rectangle([bl, bt, br, bb], radius=sx * 0.12, fill=STEEL)
    # shackle (closed): top arc + two legs reaching body top
    cx = sx * 0.5
    sr = sx * 0.21
    say = sy * 0.42  # shackle bottom y (meets body top)
    cyc = say - sr * 0.15
    d.arc([cx - sr, cyc - sr, cx + sr, cyc + sr], 180, 360, fill=STEEL, width=bw)
    d.line([cx - sr, cyc, cx - sr, say], fill=STEEL, width=bw)
    d.line([cx + sr, cyc, cx + sr, say], fill=STEEL, width=bw)
    # keyhole (cut-out look via darker dot+slit)
    dark = (8, 22, 40, 255)
    kr = sx * 0.075
    kcy = (bt + bb) / 2 - sy * 0.04
    d.ellipse([cx - kr, kcy - kr, cx + kr, kcy + kr], fill=dark)
    d.line([cx, kcy, cx, kcy + sy * 0.14], fill=dark, width=int(kr * 1.3))
    save(img, "icon_lock.png", 52, 60)


def make_signal():
    """4 ascending light bars + small dot (cellular signal)."""
    W, H = 30, 26
    img, d = canvas(W, H)
    sx, sy = W * SS, H * SS
    base = sy * 0.86
    bw = sx * 0.135
    gap = sx * 0.075
    heights = [0.30, 0.50, 0.68, 0.86]
    x = sx * 0.18
    r = bw * 0.28
    for hfrac in heights:
        top = base - sy * hfrac
        d.rounded_rectangle([x, top, x + bw, base], radius=r, fill=SIGNAL)
        x += bw + gap
    # small leading dot
    dot = sx * 0.05
    d.ellipse([sx * 0.06 - dot, base - dot, sx * 0.06 + dot, base + dot], fill=SIGNAL)
    save(img, "icon_signal.png", 60, 52)


def main():
    make_settings_badge("icon_settings_wifi.png", _wifi)
    make_settings_badge("icon_settings_sun.png", _sun)
    make_settings_badge("icon_settings_info.png", _monitor)     # 关于设备
    make_settings_badge("icon_settings_network.png", _info)     # 网络信息
    make_wifi_small()
    make_wifi_connected()
    make_lock()
    make_signal()


if __name__ == "__main__":
    main()
