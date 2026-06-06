#!/usr/bin/env python3
"""Approximate renderer for .pen scene-graph files, for layout verification.
Not pixel-identical to the real Pencil engine, but faithful to node geometry,
so it reveals overlaps / duplicates / misplacement.
"""
import json, sys, os, math
from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.dirname(os.path.abspath(__file__))
FONT_PATH = "/System/Library/Fonts/Supplemental/Arial Unicode.ttf"

_font_cache = {}
def font(size, weight):
    key = (size, weight)
    if key not in _font_cache:
        _font_cache[key] = ImageFont.truetype(FONT_PATH, size)
    return _font_cache[key]

def parse_color(c):
    if c is None:
        return None
    if isinstance(c, str) and c.startswith('#'):
        h = c[1:]
        if len(h) == 6:
            h += 'FF'
        r = int(h[0:2], 16); g = int(h[2:4], 16); b = int(h[4:6], 16); a = int(h[6:8], 16)
        return (r, g, b, a)
    return None

def load_img(url):
    p = url if os.path.isabs(url) else os.path.join(ROOT, url)
    if not os.path.exists(p):
        return None
    return Image.open(p).convert('RGBA')

def rounded_mask(w, h, r):
    m = Image.new('L', (w, h), 0)
    d = ImageDraw.Draw(m)
    r = max(0, min(r, w//2, h//2))
    if r > 0:
        d.rounded_rectangle([0, 0, w-1, h-1], radius=r, fill=255)
    else:
        d.rectangle([0, 0, w-1, h-1], fill=255)
    return m

def draw_gradient(w, h, fill):
    gt = fill.get('gradientType', 'linear')
    stops = fill.get('stops', [])
    cols = [parse_color(s.get('color')) for s in stops]
    if not cols:
        return Image.new('RGBA', (w, h), (0,0,0,0))
    img = Image.new('RGBA', (w, h), (0,0,0,0))
    px = img.load()
    n = len(cols)
    def lerp(a, b, t):
        return tuple(int(a[i] + (b[i]-a[i])*t) for i in range(4))
    def sample(t):
        t = max(0.0, min(1.0, t))
        if n == 1:
            return cols[0]
        pos = t*(n-1); i = int(pos); f = pos-i
        if i >= n-1:
            return cols[-1]
        return lerp(cols[i], cols[i+1], f)
    cx, cy = w/2, h/2
    maxr = math.hypot(cx, cy)
    for yy in range(h):
        for xx in range(w):
            if gt == 'radial':
                t = math.hypot(xx-cx, yy-cy)/maxr
            else:
                t = xx/max(1, w-1)
            px[xx, yy] = sample(t)
    return img

def draw_node(node, base, ox, oy):
    t = node.get('type')
    x = ox + node.get('x', 0); y = oy + node.get('y', 0)
    w = node.get('width', 0) or 0; h = node.get('height', 0) or 0
    fill = node.get('fill')
    cr = node.get('cornerRadius') or 0

    if t in ('frame', 'rectangle'):
        if isinstance(fill, dict) and fill.get('type') == 'image':
            im = load_img(fill.get('url', ''))
            if im is not None:
                im = im.resize((max(1,int(w)), max(1,int(h))))
                if cr > 0:
                    m = rounded_mask(int(w), int(h), int(cr))
                    base.paste(im, (int(x), int(y)), Image.composite(im.split()[3], Image.new('L',(int(w),int(h)),0), m) if False else m if im.mode!='RGBA' else _alpha_mask(im, m))
                else:
                    base.paste(im, (int(x), int(y)), im)
        elif isinstance(fill, dict) and fill.get('type') == 'gradient':
            g = draw_gradient(int(w), int(h), fill)
            if cr > 0:
                m = rounded_mask(int(w), int(h), int(cr))
                base.paste(g, (int(x), int(y)), _alpha_mask(g, m))
            else:
                base.paste(g, (int(x), int(y)), g)
        else:
            col = parse_color(fill)
            if col and col[3] > 0:
                layer = Image.new('RGBA', (max(1,int(w)), max(1,int(h))), col)
                m = rounded_mask(int(w), int(h), int(cr)) if cr > 0 else None
                base.paste(layer, (int(x), int(y)), _alpha_mask(layer, m) if m is not None else layer)
        # stroke
        sc = parse_color(node.get('stroke'))
        sw = node.get('strokeWidth')
        if sc and sw:
            d = ImageDraw.Draw(base)
            if cr > 0:
                d.rounded_rectangle([x, y, x+w-1, y+h-1], radius=cr, outline=sc, width=int(sw))
            else:
                d.rectangle([x, y, x+w-1, y+h-1], outline=sc, width=int(sw))

    elif t == 'ellipse':
        d = ImageDraw.Draw(base)
        col = parse_color(fill)
        sc = parse_color(node.get('stroke')); sw = node.get('strokeWidth')
        d.ellipse([x, y, x+w-1, y+h-1], fill=col, outline=sc, width=int(sw) if sw else 1)

    elif t == 'line':
        d = ImageDraw.Draw(base)
        sc = parse_color(node.get('stroke')) or (255,255,255,255)
        sw = int(node.get('strokeWidth') or 2)
        d.line([x, y, x+w, y+h], fill=sc, width=sw)

    elif t == 'text':
        d = ImageDraw.Draw(base)
        content = node.get('content', '')
        fs = int(node.get('fontSize', 14))
        fw = node.get('fontWeight', 400)
        col = parse_color(fill) or (255,255,255,255)
        f = font(fs, fw)
        align = node.get('textAlign')
        stroke_w = 1 if (isinstance(fw,(int,float)) and fw >= 700) else 0
        if align == 'center' and w:
            d.text((x + w/2, y), content, font=f, fill=col, anchor='ma',
                   stroke_width=stroke_w, stroke_fill=col)
        elif align == 'right' and w:
            d.text((x + w, y), content, font=f, fill=col, anchor='ra',
                   stroke_width=stroke_w, stroke_fill=col)
        else:
            d.text((x, y), content, font=f, fill=col, anchor='la',
                   stroke_width=stroke_w, stroke_fill=col)

    for c in node.get('children', []):
        draw_node(c, base, x, y)

def _alpha_mask(rgba_img, extra_mask):
    a = rgba_img.split()[3]
    if extra_mask is None:
        return a
    return Image.composite(a, Image.new('L', rgba_img.size, 0), extra_mask)

def main():
    doc = json.load(open(os.path.join(ROOT, 'design.pen')))
    frames = doc['children']
    outdir = '/tmp/penrender'
    os.makedirs(outdir, exist_ok=True)
    for i, fr in enumerate(frames, 1):
        w = int(fr.get('width', 480)); h = int(fr.get('height', 320))
        base = Image.new('RGBA', (w, h), (1, 8, 20, 255))
        # render frame fill + children, treating frame origin as 0,0
        node = dict(fr); node['x'] = 0; node['y'] = 0
        draw_node(node, base, 0, 0)
        base.convert('RGB').save(os.path.join(outdir, f'page_{i}.png'))
    print("rendered", len(frames), "pages to", outdir)

if __name__ == '__main__':
    main()
