#!/usr/bin/env python3
"""Generate Libtool 1.0 launcher icons (PNG, stdlib only).

Why this script exists: the original launcher icons (.webp) are binary and
cannot be pushed through the GitHub snapshot connector (UTF-8 text only).
CI runs this script before the Gradle build so `AndroidManifest.xml`
(`@mipmap/ic_launcher` / `@mipmap/ic_launcher_round`) still resolves.

Design: dark graphite rounded square, emerald ring, emerald "L", gold dot.
Round variant: transparent background, solid emerald disc, dark "L".
Sizes follow Android density buckets: mdpi 48, hdpi 72, xhdpi 96,
xxhdpi 144, xxxhdpi 192.

Usage: python3 tools/make_icons.py   (run from the Libtool project root)
"""

import os
import struct
import sys
import zlib

BG = (13, 17, 23, 255)        # #0D1117 graphite
EMERALD = (46, 230, 168, 255)  # #2EE6A8
GOLD = (255, 212, 121, 255)    # #FFD479
DARK = (13, 17, 23, 255)

SIZES = {
    "mipmap-mdpi": 48,
    "mipmap-hdpi": 72,
    "mipmap-xhdpi": 96,
    "mipmap-xxhdpi": 144,
    "mipmap-xxxhdpi": 192,
}


def _chunk(kind, data):
    out = struct.pack(">I", len(data)) + kind + data
    out += struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)
    return out


def write_png(path, width, height, pixels):
    """pixels: list of rows, each a list of (r, g, b, a) tuples."""
    raw = b"".join(
        b"\x00" + b"".join(bytes(px) for px in row) for row in pixels
    )
    png = (
        b"\x89PNG\r\n\x1a\n"
        + _chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
        + _chunk(b"IDAT", zlib.compress(raw, 9))
        + _chunk(b"IEND", b"")
    )
    with open(path, "wb") as fh:
        fh.write(png)


def _inside_rounded_rect(x, y, w, h, r):
    if x < r and y < r:
        return (x - r) ** 2 + (y - r) ** 2 <= r * r
    if x >= w - r and y < r:
        return (x - (w - r)) ** 2 + (y - r) ** 2 <= r * r
    if x < r and y >= h - r:
        return (x - r) ** 2 + (y - (h - r)) ** 2 <= r * r
    if x >= w - r and y >= h - r:
        return (x - (w - r)) ** 2 + (y - (h - r)) ** 2 <= r * r
    return 0 <= x < w and 0 <= y < h


def _is_l_shape(x, y, w, h):
    # Vertical bar + bottom bar of the "L", in unit coordinates.
    vx0, vx1 = 0.34 * w, 0.46 * w
    vy0, vy1 = 0.26 * h, 0.74 * h
    hx0, hx1 = 0.34 * w, 0.68 * w
    hy0, hy1 = 0.62 * h, 0.74 * h
    return (vx0 <= x < vx1 and vy0 <= y < vy1) or (
        hx0 <= x < hx1 and hy0 <= y < hy1
    )


def _is_gold_dot(x, y, w, h):
    cx, cy, r = 0.68 * w, 0.30 * h, 0.055 * w
    return (x - cx) ** 2 + (y - cy) ** 2 <= r * r


def render(size, round_icon):
    cx = cy = size / 2.0
    pixels = []
    for y in range(size):
        row = []
        for x in range(size):
            px, py = x + 0.5, y + 0.5
            if round_icon:
                d = ((px - cx) ** 2 + (py - cy) ** 2) ** 0.5
                if d > 0.48 * size:
                    row.append((0, 0, 0, 0))
                    continue
                if _is_l_shape(px, py, size, size):
                    row.append(DARK)
                elif d > 0.42 * size:
                    row.append(EMERALD)
                else:
                    row.append(EMERALD)
            else:
                if not _inside_rounded_rect(px, py, size, size, 0.22 * size):
                    row.append((0, 0, 0, 0))
                    continue
                d = ((px - cx) ** 2 + (py - cy) ** 2) ** 0.5
                ring = 0.40 * size
                if _is_l_shape(px, py, size, size):
                    row.append(EMERALD)
                elif _is_gold_dot(px, py, size, size):
                    row.append(GOLD)
                elif ring - 0.025 * size <= d <= ring + 0.025 * size:
                    row.append(EMERALD)
                else:
                    row.append(BG)
        pixels.append(row)
    return pixels


def main():
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    res = os.path.join(root, "app", "src", "main", "res")
    for bucket, size in SIZES.items():
        outdir = os.path.join(res, bucket)
        os.makedirs(outdir, exist_ok=True)
        for name, is_round in (("ic_launcher", False),
                               ("ic_launcher_round", True)):
            path = os.path.join(outdir, name + ".png")
            write_png(path, size, size, render(size, is_round))
            print("wrote", os.path.relpath(path, root))
    return 0


if __name__ == "__main__":
    sys.exit(main())
