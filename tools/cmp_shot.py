#!/usr/bin/env python3
"""Compare a PPM screenshot against assets/preview_page_<N>.png (sampled mean abs pixel diff)."""
import sys
from PIL import Image

def read_ppm(path):
    with open(path, 'rb') as f:
        assert f.readline().strip() == b'P6', "not a P6 ppm"
        w, h = map(int, f.readline().split())
        f.readline()
        data = f.read(w * h * 3)
    return w, h, data

def main():
    page = int(sys.argv[1]); ppm = sys.argv[2]
    ref = f"assets/preview_page_{page}.png"
    w, h, shot = read_ppm(ppm)
    im = Image.open(ref).convert('RGB').resize((w, h))
    rb = im.tobytes()
    n = min(len(shot), len(rb))
    samples = range(0, n, 997)
    diff = sum(abs(shot[i] - rb[i]) for i in samples)
    mean = diff / max(1, len(list(samples)))
    print(f"page {page} mean abs pixel diff (sampled): {mean:.2f}")
    sys.exit(0 if mean < 40 else 1)

if __name__ == '__main__':
    main()
