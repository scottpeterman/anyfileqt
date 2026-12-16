#!/usr/bin/env python3
"""assets/make_icons.py -- draws AnyFile's icon and writes every format.

    python3 assets/make_icons.py          (needs: pip install cairocffi)

Writes, next to this script:
    anyfile.icns            macOS: Apple's icon grid, a rounded tile inset
                            in the canvas with a soft shadow, 16 to 1024 px
    anyfile.ico             Windows: 16 to 256 px
    anyfile-<N>.png         Linux hicolor sizes 16 to 512, also compiled into
                            the app as its window icon (app/CMakeLists.txt)

Drawn in code, not exported from an editor, so changing a colour or a
proportion is an edit here and a re-run. Small sizes are drawn with less
detail rather than shrunk: at 16 and 24 px the list on the sheet is dropped.

The .icns and .ico containers are written directly: both are a short header
followed by PNG images, which every macOS since 10.7 and Windows since Vista
read.
"""
import io
import math
import os
import struct

import cairocffi as cairo

HERE = os.path.dirname(os.path.abspath(__file__))

BLUE_TOP = (0.247, 0.522, 0.957)      # #3f85f4
BLUE_BOTTOM = (0.106, 0.263, 0.651)   # #1b43a6
AMBER_BACK = (0.851, 0.565, 0.098)    # #d99019
AMBER_FRONT_TOP = (0.996, 0.835, 0.341)
AMBER_FRONT_BOTTOM = (0.961, 0.620, 0.133)
ACCENTS = [(0.231, 0.510, 0.965), (0.133, 0.773, 0.369), (0.937, 0.267, 0.267)]


def rounded(ctx, x, y, w, h, r):
    r = min(r, w / 2, h / 2)
    ctx.new_sub_path()
    ctx.arc(x + w - r, y + r, r, -math.pi / 2, 0)
    ctx.arc(x + w - r, y + h - r, r, 0, math.pi / 2)
    ctx.arc(x + r, y + h - r, r, math.pi / 2, math.pi)
    ctx.arc(x + r, y + r, r, math.pi, 3 * math.pi / 2)
    ctx.close_path()


def vgrad(y0, y1, top, bottom):
    g = cairo.LinearGradient(0, y0, 0, y1)
    g.add_color_stop_rgb(0, *top)
    g.add_color_stop_rgb(1, *bottom)
    return g


def draw(size, mac):
    """One square image of the icon at `size` pixels."""
    surf = cairo.ImageSurface(cairo.FORMAT_ARGB32, size, size)
    ctx = cairo.Context(surf)
    s = size / 1024.0
    ctx.scale(s, s)

    # The tile. Apple's grid: an 824 px body centred in 1024 with a corner of
    # about 185. Elsewhere the tile fills the canvas, so 16 px stays legible.
    if mac:
        bx, by, bw, br = 100, 100, 824, 185
        # Shadow: a few widening, fading copies under the tile.
        for i in range(12, 0, -1):
            a = 0.022 * (13 - i) / 12
            rounded(ctx, bx - i, by - i + 12, bw + 2 * i, bw + 2 * i, br + i)
            ctx.set_source_rgba(0, 0, 0, a)
            ctx.fill()
    else:
        bx, by, bw, br = 24, 24, 976, 200
    rounded(ctx, bx, by, bw, bw, br)
    ctx.set_source(vgrad(by, by + bw, BLUE_TOP, BLUE_BOTTOM))
    ctx.fill_preserve()
    # A faint light along the top edge.
    hl = cairo.LinearGradient(0, by, 0, by + bw * 0.5)
    hl.add_color_stop_rgba(0, 1, 1, 1, 0.18)
    hl.add_color_stop_rgba(1, 1, 1, 1, 0.0)
    ctx.set_source(hl)
    ctx.fill()

    def u(fx, fy):  # a point in the tile, from fractions of its size
        return bx + fx * bw, by + fy * bw

    detail = size >= 32

    # Folder back, with its tab.
    x0, y0 = u(0.15, 0.29)
    x1, y1 = u(0.85, 0.80)
    tx1, ty0 = u(0.43, 0.235)
    ctx.new_path()
    r = bw * 0.035
    ctx.move_to(x0, y0 + r)
    ctx.line_to(x0, ty0 + r)
    ctx.arc(x0 + r, ty0 + r, r, math.pi, 3 * math.pi / 2)
    ctx.line_to(tx1 - r * 1.5, ty0)
    ctx.line_to(tx1 + r * 0.8, y0)
    ctx.line_to(x1 - r, y0)
    ctx.arc(x1 - r, y0 + r, r, -math.pi / 2, 0)
    ctx.line_to(x1, y1 - r)
    ctx.arc(x1 - r, y1 - r, r, 0, math.pi / 2)
    ctx.line_to(x0 + r, y1)
    ctx.arc(x0 + r, y1 - r, r, math.pi / 2, math.pi)
    ctx.close_path()
    ctx.set_source_rgb(*AMBER_BACK)
    ctx.fill()

    # The sheet: a file listing, rising out of the folder.
    sx, sy = u(0.24, 0.17)
    sw, sh = bw * 0.52, bw * 0.50
    rounded(ctx, sx + bw * 0.008, sy + bw * 0.012, sw, sh, bw * 0.025)
    ctx.set_source_rgba(0, 0, 0, 0.18)
    ctx.fill()
    rounded(ctx, sx, sy, sw, sh, bw * 0.025)
    ctx.set_source_rgb(0.985, 0.988, 0.995)
    ctx.fill()
    if detail:
        for i, accent in enumerate(ACCENTS):
            ly = sy + sh * (0.15 + i * 0.18)
            dot = bw * 0.055
            rounded(ctx, sx + sw * 0.09, ly, dot, dot, dot * 0.22)
            ctx.set_source_rgb(*accent)
            ctx.fill()
            rounded(ctx, sx + sw * 0.09 + dot * 1.45, ly + dot * 0.3, sw * (0.62 - 0.1 * (i % 2)),
                    dot * 0.42, dot * 0.21)
            ctx.set_source_rgb(0.72, 0.75, 0.80)
            ctx.fill()

    # Folder front: lighter, a little wider at the bottom than the top.
    fx0, fy0 = u(0.13, 0.45)
    fx1, fy1 = u(0.87, 0.82)
    inset = bw * 0.025
    rr = bw * 0.04
    ctx.new_path()
    ctx.move_to(fx0 + inset + rr, fy0)
    ctx.line_to(fx1 - inset - rr, fy0)
    ctx.curve_to(fx1 - inset, fy0, fx1 - inset, fy0, fx1 - inset + rr * 0.1, fy0 + rr)
    ctx.line_to(fx1, fy1 - rr)
    ctx.curve_to(fx1, fy1, fx1, fy1, fx1 - rr, fy1)
    ctx.line_to(fx0 + rr, fy1)
    ctx.curve_to(fx0, fy1, fx0, fy1, fx0, fy1 - rr)
    ctx.line_to(fx0 + inset - rr * 0.1, fy0 + rr)
    ctx.curve_to(fx0 + inset, fy0, fx0 + inset, fy0, fx0 + inset + rr, fy0)
    ctx.close_path()
    ctx.set_source(vgrad(fy0, fy1, AMBER_FRONT_TOP, AMBER_FRONT_BOTTOM))
    ctx.fill_preserve()
    ctx.set_source_rgba(1, 1, 1, 0.35)
    ctx.set_line_width(bw * 0.006)
    ctx.stroke()

    if detail:
        # Two panes on the folder's front: one window, two halves.
        px0, py0 = u(0.33, 0.56)
        pw, ph = bw * 0.34, bw * 0.17
        ctx.set_line_width(bw * 0.016)
        ctx.set_source_rgba(1, 1, 1, 0.85)
        rounded(ctx, px0, py0, pw, ph, bw * 0.02)
        ctx.stroke()
        ctx.move_to(px0 + pw / 2, py0 + bw * 0.01)
        ctx.line_to(px0 + pw / 2, py0 + ph - bw * 0.01)
        ctx.stroke()

    out = io.BytesIO()
    surf.write_to_png(out)
    return out.getvalue()


def write_icns(path):
    # (type, pixels). ic11-ic14 are the @2x sizes (16@2x is 32 px, and so on).
    # Not icp4/icp5/icp6: PNG data in those small legacy slots is not read
    # reliably by every macOS, and the system scales down from ic11 instead.
    types = [(b"ic11", 32), (b"ic12", 64), (b"ic07", 128), (b"ic13", 256), (b"ic08", 256),
             (b"ic14", 512), (b"ic09", 512), (b"ic10", 1024)]
    cache = {}
    body = b""
    for t, px in types:
        png = cache.setdefault(px, draw(px, mac=True))
        body += t + struct.pack(">I", 8 + len(png)) + png
    with open(path, "wb") as f:
        f.write(b"icns" + struct.pack(">I", 8 + len(body)) + body)


def write_ico(path):
    sizes = [16, 24, 32, 48, 64, 128, 256]
    images = [draw(px, mac=False) for px in sizes]
    head = struct.pack("<HHH", 0, 1, len(sizes))
    offset = 6 + 16 * len(sizes)
    entries = b""
    for px, png in zip(sizes, images):
        dim = 0 if px >= 256 else px  # 0 means 256 in an ICONDIRENTRY
        entries += struct.pack("<BBBBHHII", dim, dim, 0, 0, 1, 32, len(png), offset)
        offset += len(png)
    with open(path, "wb") as f:
        f.write(head + entries + b"".join(images))


def main():
    write_icns(os.path.join(HERE, "anyfile.icns"))
    write_ico(os.path.join(HERE, "anyfile.ico"))
    for px in (16, 24, 32, 48, 64, 128, 256, 512):
        with open(os.path.join(HERE, f"anyfile-{px}.png"), "wb") as f:
            f.write(draw(px, mac=False))
    # Nothing else may be called anyfile-*.png here: bundle-linux.sh installs
    # every one of them as a hicolor size named by its suffix.
    print("wrote", ", ".join(sorted(os.listdir(HERE))))


if __name__ == "__main__":
    main()
