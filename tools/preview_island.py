"""Preview MiniWorld island generation (mirrors src/worldgen.cpp terrain step) -> PNG.
Usage: python tools/preview_island.py out.png [seed ...]
"""
import math
import sys
from PIL import Image

M = 0xFFFFFFFF
W = H = 96


def hash32(x):
    x &= M
    x ^= x >> 16; x = (x * 0x7feb352d) & M
    x ^= x >> 15; x = (x * 0x846ca68b) & M
    x ^= x >> 16
    return x


def hnoise(xi, yi, s):
    return (hash32(((xi * 73856093) & M) ^ ((yi * 19349663) & M) ^ s) & 0xFFFF) / 65535.0


def vnoise(x, y, s):
    xi, yi = math.floor(x), math.floor(y)
    fx, fy = x - xi, y - yi
    sx, sy = fx * fx * (3 - 2 * fx), fy * fy * (3 - 2 * fy)
    a, b = hnoise(xi, yi, s), hnoise(xi + 1, yi, s)
    c, d = hnoise(xi, yi + 1, s), hnoise(xi + 1, yi + 1, s)
    return (a * (1 - sx) + b * sx) * (1 - sy) + (c * (1 - sx) + d * sx) * sy


def fbm(x, y, s):
    a, f, tot, norm = 0.5, 1.0, 0.0, 0.0
    for o in range(5):
        tot += a * vnoise(x * f, y * f, (s + o * 1013) & M); norm += a; a *= 0.5; f *= 2
    return tot / norm


COL = {"deep": (24, 52, 112), "water": (58, 128, 190), "sand": (222, 204, 146), "grass": (84, 164, 64),
       "forest": (46, 126, 46), "pine": (30, 100, 60), "hill": (150, 130, 96), "mountain": (110, 110, 120)}


def gen(seed):
    cx = cy = W / 2
    ang = (hash32(seed + 5) % 628) / 100.0
    ca, sa = math.cos(ang), math.sin(ang)
    stretch = 0.85 + (hash32(seed + 9) % 30) / 100.0
    grid = []
    for y in range(H):
        row = []
        for x in range(W):
            dx, dy = (x - cx) / (W * 0.5), (y - cy) / (H * 0.5)
            rx, ry = dx * ca - dy * sa, (dx * sa + dy * ca) * stretch
            d2 = rx * rx + ry * ry
            e = fbm(x * 0.045, y * 0.045, seed)
            h = e * 0.95 + (1.0 - d2 * 1.15) * 0.6 - 0.64
            m = fbm(x * 0.07, y * 0.07, seed + 999)
            r = fbm(x * 0.11, y * 0.11, seed + 555)
            if x < 2 or y < 2 or x >= W - 2 or y >= H - 2:
                h = -1
            if h < -0.05: t = "deep"
            elif h < 0.0: t = "water"
            elif h < 0.035: t = "sand"
            elif h < 0.33: t = ("pine" if h > 0.22 else "forest") if m > 0.50 else "grass"
            elif h < 0.42 or r < 0.5: t = "pine" if m > 0.60 else "hill"
            else: t = "mountain"
            row.append(t)
        grid.append(row)
    return grid


def main():
    out = sys.argv[1]
    seeds = [int(s) for s in sys.argv[2:]] or [1, 2, 3, 4]
    img = Image.new("RGB", (W * 2 * len(seeds) + 8 * (len(seeds) - 1), H * 2), (0, 0, 0))
    for n, s in enumerate(seeds):
        g = gen(s)
        counts = {}
        for y in range(H):
            for x in range(W):
                t = g[y][x]
                counts[t] = counts.get(t, 0) + 1
                for a in range(2):
                    for b in range(2):
                        img.putpixel((n * (W * 2 + 8) + x * 2 + a, y * 2 + b), COL[t])
        land = sum(v for k, v in counts.items() if k not in ("deep", "water"))
        print(s, "land", land, {k: round(v * 100 / (W * H)) for k, v in sorted(counts.items())})
    img = img.resize((img.width * 2, img.height * 2), Image.NEAREST)
    img.save(out)


if __name__ == "__main__":
    main()
