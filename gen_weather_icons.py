#!/usr/bin/env python3
"""Unified weather icon set for design.pen (pages 2 天气时钟 & 3 天气预报).

All icons share ONE canvas size (132x92) so both pages reuse the same files —
the page just sizes its node (page2 hero ~88px, page3 forecast ~62px).
Style matches assets/preview_page_2/3.png: soft white cloud (top-light / bottom
gray gradient), warm sun, cyan rain. Drawn supersampled then LANCZOS-downscaled.
"""
import math
from PIL import Image, ImageDraw

OUT = "assets"
SS = 8
W, H = 132, 92                      # uniform icon size for the whole set
DW, DH = W * SS, H * SS

CLOUD_TOP = (248, 251, 255)
CLOUD_BOT = (197, 213, 229)
CLOUD_TOP_GREY = (228, 236, 245)    # 阴 overcast: cooler/greyer
CLOUD_BOT_GREY = (170, 187, 205)
RAIN = (0, 196, 251, 255)
SNOW = (224, 244, 255, 255)
BOLT = (255, 200, 54, 255)
SUN_CORE = (255, 226, 102)
SUN_EDGE = (255, 168, 50)
SUN_RAY = (255, 196, 64, 255)


def vgrad_masked(mask, top, bot):
    """Return RGBA the size of mask, filled with a vertical gradient, clipped to mask."""
    w, h = mask.size
    grad = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    px = grad.load()
    for y in range(h):
        t = y / (h - 1)
        col = tuple(int(top[i] + (bot[i] - top[i]) * t) for i in range(3)) + (255,)
        for x in range(w):
            px[x, y] = col
    out = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    out.paste(grad, (0, 0), mask)
    return out


def cloud_mask(cx, cyb, cw, ch):
    """L-mask of a fluffy cloud silhouette in DWxDH supersampled space."""
    m = Image.new("L", (DW, DH), 0)
    d = ImageDraw.Draw(m)
    # flat rounded base
    bt = cyb - 0.34 * ch
    d.rounded_rectangle([cx - cw / 2, bt, cx + cw / 2, cyb],
                        radius=0.30 * ch, fill=255)
    # lumps
    def disc(ox, oy, r):
        d.ellipse([cx + ox - r, cyb + oy - r, cx + ox + r, cyb + oy + r], fill=255)
    disc(-0.27 * cw, -0.30 * ch, 0.23 * cw)
    disc(-0.01 * cw, -0.52 * ch, 0.31 * cw)
    disc(+0.29 * cw, -0.31 * ch, 0.25 * cw)
    return m


def draw_cloud(base, cx, cyb, cw, ch, top=CLOUD_TOP, bot=CLOUD_BOT):
    m = cloud_mask(cx, cyb, cw, ch)
    base.alpha_composite(vgrad_masked(m, top, bot))
    return m


def draw_sun(base, cx, cy, R, rays=True):
    layer = Image.new("RGBA", (DW, DH), (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    if rays:
        rw = int(R * 0.16)
        for k in range(12):
            a = math.radians(k * 30)
            x0, y0 = cx + R * 1.22 * math.cos(a), cy + R * 1.22 * math.sin(a)
            x1, y1 = cx + R * 1.62 * math.cos(a), cy + R * 1.62 * math.sin(a)
            d.line([x0, y0, x1, y1], fill=SUN_RAY, width=rw)
    # radial disc
    disc = Image.new("RGBA", (DW, DH), (0, 0, 0, 0))
    dp = disc.load()
    for y in range(int(cy - R), int(cy + R) + 1):
        for x in range(int(cx - R), int(cx + R) + 1):
            dx, dy = x - cx, y - cy
            dd = math.hypot(dx, dy)
            if dd <= R:
                t = dd / R
                col = tuple(int(SUN_CORE[i] + (SUN_EDGE[i] - SUN_CORE[i]) * t) for i in range(3))
                dp[x, y] = col + (255,)
    layer.alpha_composite(disc)
    base.alpha_composite(layer)


def draw_rain(base, cx, cyb, cw, n=3):
    d = ImageDraw.Draw(base)
    sw = int(0.022 * DW)
    span = cw * 0.62
    y0 = cyb + 0.02 * DH
    y1 = y0 + 0.16 * DH
    for i in range(n):
        x = cx - span / 2 + span * (i / (n - 1)) if n > 1 else cx
        d.line([x + 0.03 * DW, y0, x - 0.02 * DW, y1], fill=RAIN, width=sw)
        # droplet head
        r = sw * 0.7
        d.ellipse([x + 0.03 * DW - r, y0 - r, x + 0.03 * DW + r, y0 + r], fill=RAIN)


def draw_snow(base, cx, cyb, cw, n=3):
    d = ImageDraw.Draw(base)
    span = cw * 0.6
    yc = cyb + 0.09 * DH
    r = 0.035 * DW
    sw = int(0.014 * DW)
    for i in range(n):
        x = cx - span / 2 + span * (i / (n - 1)) if n > 1 else cx
        y = yc + (0.05 * DH if i % 2 else 0)
        for a in (0, 60, 120):
            ar = math.radians(a)
            d.line([x - r * math.cos(ar), y - r * math.sin(ar),
                    x + r * math.cos(ar), y + r * math.sin(ar)], fill=SNOW, width=sw)


def draw_bolt(base, cx, cyb):
    d = ImageDraw.Draw(base)
    s = 0.16 * DW
    pts = [(cx + 0.05 * s, cyb), (cx + 1.1 * s, cyb),
           (cx + 0.35 * s, cyb + 1.5 * s), (cx + 0.95 * s, cyb + 1.45 * s),
           (cx - 0.45 * s, cyb + 3.4 * s), (cx + 0.15 * s, cyb + 1.7 * s),
           (cx - 0.55 * s, cyb + 1.75 * s)]
    d.polygon(pts, fill=BOLT)


def newbase():
    return Image.new("RGBA", (DW, DH), (0, 0, 0, 0))


def save(base, name):
    base.resize((W, H), Image.LANCZOS).save(f"{OUT}/{name}")
    print("wrote", name, f"{W}x{H}")


# ---- the set ----
def make_sunny():
    b = newbase()
    draw_sun(b, DW * 0.5, DH * 0.46, DW * 0.20)
    save(b, "icon_wx_sunny.png")


def make_partly():
    b = newbase()
    draw_sun(b, DW * 0.66, DH * 0.34, DW * 0.155)
    draw_cloud(b, DW * 0.44, DH * 0.80, DW * 0.66, DH * 0.60)
    save(b, "icon_wx_partly.png")


def make_cloudy():
    b = newbase()
    draw_cloud(b, DW * 0.5, DH * 0.76, DW * 0.74, DH * 0.62, CLOUD_TOP_GREY, CLOUD_BOT_GREY)
    save(b, "icon_wx_cloudy.png")


def make_rain():
    b = newbase()
    draw_cloud(b, DW * 0.5, DH * 0.60, DW * 0.72, DH * 0.56)
    draw_rain(b, DW * 0.5, DH * 0.60, DW * 0.72)
    save(b, "icon_wx_rain.png")


def make_thunder():
    b = newbase()
    draw_cloud(b, DW * 0.5, DH * 0.56, DW * 0.72, DH * 0.54, CLOUD_TOP_GREY, CLOUD_BOT_GREY)
    draw_bolt(b, DW * 0.5, DH * 0.56)
    save(b, "icon_wx_thunder.png")


def make_snow():
    b = newbase()
    draw_cloud(b, DW * 0.5, DH * 0.60, DW * 0.72, DH * 0.56)
    draw_snow(b, DW * 0.5, DH * 0.60, DW * 0.72)
    save(b, "icon_wx_snow.png")


def main():
    make_sunny(); make_partly(); make_cloudy()
    make_rain(); make_thunder(); make_snow()


if __name__ == "__main__":
    main()
