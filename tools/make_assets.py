#!/usr/bin/env python3
"""
Havenby Lantern - build the graphical UI's assets on a development host.

Nothing here runs on QNX. The output is a handful of small binary files in
gui/assets that lantern_gui loads at start:

  *.lfn   glyph atlas: one typeface at one pixel size, with kerning
  *.lim   image: the lantern drawing, as a body layer and a light layer

Requires: python3, Pillow (with raqm), cairocffi, numpy.
Fonts (SIL Open Font License 1.1, see gui/assets/FONT_LICENSES.txt):
  Cormorant Garamond, Jost - pass the folder that holds the .ttf files.

  python3 tools/make_assets.py <font-folder> gui/assets
"""
import math
import struct
import sys
import zlib

import cairocffi as cairo
import numpy as np
from PIL import Image, ImageFilter, ImageFont

CHARS = [chr(c) for c in range(32, 127)] + list("’“”—–·…µ")

# name -> (font file, pixel size)
FONTS = {
    "serif_72": ("Cormorant-Medium.ttf", 72),
    "serif_52": ("Cormorant-Medium.ttf", 52),
    "serif_40": ("Cormorant-Medium.ttf", 40),
    "serifi_30": ("Cormorant-Italic.ttf", 30),
    "serifi_24": ("Cormorant-Italic.ttf", 24),
    "sans_24": ("Jost-Regular.ttf", 24),
    "sans_19": ("Jost-Regular.ttf", 19),
    "sans_16": ("Jost-Regular.ttf", 16),
    "sansm_13": ("Jost-Medium.ttf", 13),
    "sansl_38": ("Jost-Light.ttf", 38),
}


def pack(tag, header, payload):
    z = zlib.compress(payload, 9)
    return tag + header + struct.pack("<II", len(payload), len(z)) + z


SS = 4  # glyphs are drawn 4x too large, then reduced: once per quarter-pixel
        # position, so small text keeps even letter spacing on screen


def build_font(path, px):
    font = ImageFont.truetype(path, px * SS, layout_engine=ImageFont.Layout.RAQM)
    ascent, descent = (round(v / SS) for v in font.getmetrics())
    glyphs = []
    placed = []
    x = y = 1
    row_h = 0
    atlas_w = 1024
    for ch in CHARS:
        adv64 = round(font.getlength(ch) / SS * 64)
        mask, (ox, oy) = font.getmask2(ch, mode="L", anchor="ls")
        w4, h4 = mask.size
        if w4 == 0 or h4 == 0:
            glyphs += [(ord(ch), 0, 0, 0, 0, 0, 0, adv64)] * SS
            continue
        hi = np.frombuffer(bytes(mask), np.uint8).reshape(h4, w4).astype(np.float32)
        x0 = (ox // SS) * SS
        y0 = (oy // SS) * SS
        for phase in range(SS):
            padl = ox - x0 + phase
            padt = oy - y0
            cw = -(-(padl + w4) // SS) * SS
            chh = -(-(padt + h4) // SS) * SS
            canvas = np.zeros((chh, cw), np.float32)
            canvas[padt:padt + h4, padl:padl + w4] = hi
            low = canvas.reshape(chh // SS, SS, cw // SS, SS).mean(axis=(1, 3))
            low = np.clip(low + 0.5, 0, 255).astype(np.uint8)
            cols = np.flatnonzero(low.max(axis=0))
            rows = np.flatnonzero(low.max(axis=1))
            if len(cols) == 0:
                glyphs.append((ord(ch), 0, 0, 0, 0, 0, 0, adv64))
                continue
            low = low[rows[0]:rows[-1] + 1, cols[0]:cols[-1] + 1]
            h, w = low.shape
            if x + w + 1 > atlas_w:
                x = 1
                y += row_h + 1
                row_h = 0
            placed.append((low, x, y))
            glyphs.append((ord(ch), x, y, w, h, x0 // SS + int(cols[0]),
                           y0 // SS + int(rows[0]), adv64))
            x += w + 1
            row_h = max(row_h, h)
    atlas_h = y + row_h + 1
    atlas = np.zeros((atlas_h, atlas_w), np.uint8)
    for low, gx, gy in placed:
        atlas[gy:gy + low.shape[0], gx:gx + low.shape[1]] = low

    kern = []
    single = {ch: font.getlength(ch) for ch in CHARS}
    for a in CHARS:
        if a == " ":
            continue
        for b in CHARS:
            if b == " ":
                continue
            k = (font.getlength(a + b) - single[a] - single[b]) / SS
            k64 = round(k * 64)
            if abs(k64) >= 6:  # a tenth of a pixel or more
                kern.append((ord(a), ord(b), k64))
    kern.sort()
    head = struct.pack("<hhhhHHHH", px, ascent, descent, ascent + descent,
                       len(glyphs), len(kern), atlas_w, atlas_h)
    body = b"".join(struct.pack("<IHHHHhhh", *g) for g in glyphs)
    body += b"".join(struct.pack("<IIh", *k) for k in kern)
    return pack(b"LFN1", head + body, atlas.tobytes()), len(kern), atlas_h


# --------------------------------------------------------------- lantern ---

W, H = 420, 620
CX = 210.0


def surface():
    s = cairo.ImageSurface(cairo.FORMAT_ARGB32, W, H)
    return s, cairo.Context(s)


def to_np(s):
    """cairo ARGB32 (premultiplied, BGRA bytes) -> float RGBA 0..1."""
    a = np.frombuffer(s.get_data(), np.uint8).reshape(H, W, 4).astype(np.float32) / 255.0
    return a[:, :, [2, 1, 0, 3]].copy()


def blur(arr, radius):
    out = np.empty_like(arr)
    for c in range(arr.shape[2]):
        im = Image.fromarray(np.clip(arr[:, :, c] * 255.0, 0, 255).astype(np.uint8))
        out[:, :, c] = np.asarray(im.filter(ImageFilter.GaussianBlur(radius)), np.float32) / 255.0
    return out


def over(dst, src):
    """premultiplied src over premultiplied dst"""
    return src + dst * (1.0 - src[:, :, 3:4])


def rrect(c, x, y, w, h, r):
    c.new_sub_path()
    c.arc(x + w - r, y + r, r, -math.pi / 2, 0)
    c.arc(x + w - r, y + h - r, r, 0, math.pi / 2)
    c.arc(x + r, y + h - r, r, math.pi / 2, math.pi)
    c.arc(x + r, y + r, r, math.pi, 3 * math.pi / 2)
    c.close_path()


def rgb(hexs, a=1.0):
    v = int(hexs.lstrip("#"), 16)
    return ((v >> 16) / 255.0, ((v >> 8) & 255) / 255.0, (v & 255) / 255.0, a)


def vgrad(y0, y1, c0, c1):
    g = cairo.LinearGradient(0, y0, 0, y1)
    g.add_color_stop_rgba(0, *c0)
    g.add_color_stop_rgba(1, *c1)
    return g


def handle_path(c):
    c.move_to(CX - 58, 214)
    c.curve_to(CX - 96, 132, CX - 52, 84, CX, 84)
    c.curve_to(CX + 52, 84, CX + 96, 132, CX + 58, 214)


def glass_path(c):
    c.move_to(CX - 62, 224)
    c.curve_to(CX - 104, 290, CX - 104, 384, CX - 66, 452)
    c.line_to(CX + 66, 452)
    c.curve_to(CX + 104, 384, CX + 104, 290, CX + 62, 224)
    c.close_path()


def flame_path(c, s=1.0, dy=0.0):
    bx, by = CX, 416.0 + dy

    def p(x, y):
        return bx + x * s, by + y * s

    c.move_to(*p(0, -86))
    c.curve_to(*p(10, -62), *p(23, -40), *p(21, -20))
    c.curve_to(*p(19, -2), *p(8, 2), *p(0, 2))
    c.curve_to(*p(-8, 2), *p(-19, -2), *p(-21, -20))
    c.curve_to(*p(-23, -40), *p(-8, -60), *p(0, -86))
    c.close_path()


def lantern_body():
    s, c = surface()
    c.set_line_cap(cairo.LINE_CAP_ROUND)

    # handle
    handle_path(c)
    c.set_line_width(5.5)
    c.set_source(vgrad(84, 214, rgb("#342B38"), rgb("#4A3A3A")))
    c.stroke()
    # wooden grip on the handle
    rrect(c, CX - 30, 76.5, 60, 14, 7)
    c.set_source(vgrad(76, 91, rgb("#7A553B"), rgb("#4E3526")))
    c.fill()
    rrect(c, CX - 26, 78.5, 52, 2.2, 1.1)
    c.set_source_rgba(1, 0.9, 0.75, 0.16)
    c.fill()

    # chimney and cap
    rrect(c, CX - 17, 166, 34, 22, 6)
    c.set_source(vgrad(166, 188, rgb("#3A2F3A"), rgb("#241C26")))
    c.fill()
    c.move_to(CX - 70, 216)
    c.line_to(CX + 70, 216)
    c.curve_to(CX + 70, 196, CX + 40, 182, CX, 182)
    c.curve_to(CX - 40, 182, CX - 70, 196, CX - 70, 216)
    c.close_path()
    c.set_source(vgrad(182, 216, rgb("#3B303C"), rgb("#1E1820")))
    c.fill()
    rrect(c, CX - 76, 212, 152, 12, 6)
    c.set_source(vgrad(212, 224, rgb("#40343F"), rgb("#2A212A")))
    c.fill()
    # soft sheen on the cap
    c.move_to(CX - 46, 198)
    c.curve_to(CX - 30, 189, CX - 12, 186, CX + 4, 186)
    c.set_line_width(1.6)
    c.set_source_rgba(1, 0.95, 0.9, 0.10)
    c.stroke()

    # glass
    glass_path(c)
    c.set_source_rgba(1, 0.96, 0.9, 0.035)
    c.fill_preserve()
    c.set_line_width(1.4)
    c.set_source_rgba(1, 0.95, 0.88, 0.16)
    c.stroke()

    # burner
    c.save()
    c.translate(CX, 452)
    c.scale(40, 9)
    c.arc(0, 0, 1, 0, 2 * math.pi)
    c.restore()
    c.set_source_rgba(*rgb("#1C161C"))
    c.fill()
    rrect(c, CX - 9, 420, 18, 32, 3)
    c.set_source(vgrad(420, 452, rgb("#2B2228"), rgb("#161116")))
    c.fill()

    # base
    rrect(c, CX - 74, 450, 148, 36, 9)
    c.set_source(vgrad(450, 486, rgb("#382D3A"), rgb("#1B151D")))
    c.fill()
    rrect(c, CX - 88, 480, 176, 24, 10)
    c.set_source(vgrad(480, 504, rgb("#2E2530"), rgb("#141016")))
    c.fill()
    rrect(c, CX - 80, 481.5, 160, 1.6, 0.8)
    c.set_source_rgba(1, 0.95, 0.9, 0.07)
    c.fill()
    body = to_np(s)

    # glass reflections, softened
    s2, c2 = surface()
    c2.set_line_cap(cairo.LINE_CAP_ROUND)
    c2.move_to(CX - 78, 268)
    c2.curve_to(CX - 92, 312, CX - 92, 366, CX - 76, 414)
    c2.set_line_width(3.2)
    c2.set_source_rgba(1, 0.97, 0.92, 0.22)
    c2.stroke()
    c2.move_to(CX + 80, 300)
    c2.curve_to(CX + 88, 330, CX + 88, 360, CX + 82, 388)
    c2.set_line_width(2.0)
    c2.set_source_rgba(1, 0.97, 0.92, 0.09)
    c2.stroke()
    body = over(body, blur(to_np(s2), 1.3))
    return body


def lantern_light():
    """Two additive layers, RGB 0..1: the glow that follows the brightness
    setting, and the flame itself, which never looks switched off."""
    acc = np.zeros((H, W, 3), np.float32)
    flame = np.zeros((H, W, 3), np.float32)

    # light filling the glass
    s, c = surface()
    glass_path(c)
    c.clip()
    g = cairo.RadialGradient(CX, 380, 0, CX, 372, 175)
    g.add_color_stop_rgba(0.00, 1.00, 0.80, 0.50, 0.46)
    g.add_color_stop_rgba(0.30, 0.96, 0.64, 0.32, 0.34)
    g.add_color_stop_rgba(0.70, 0.86, 0.48, 0.22, 0.20)
    g.add_color_stop_rgba(1.00, 0.70, 0.36, 0.16, 0.10)
    c.set_source(g)
    c.paint()
    glass = blur(to_np(s), 1.6)[:, :, :3]
    acc += glass
    acc += blur(to_np(s), 22)[:, :, :3] * 0.55  # bloom that spills over the frame

    # flame: outer, middle, core
    for scale, dy, col, a, rad in (
        (1.00, 0.0, (1.00, 0.56, 0.20), 0.80, 6.0),
        (0.74, -1.0, (1.00, 0.80, 0.42), 0.95, 3.2),
        (0.44, -2.0, (1.00, 0.97, 0.86), 1.00, 2.0),
    ):
        s, c = surface()
        flame_path(c, scale, dy)
        c.set_source_rgba(col[0], col[1], col[2], a)
        c.fill()
        flame += blur(to_np(s), rad)[:, :, :3]
    # halo right around the flame
    s, c = surface()
    g = cairo.RadialGradient(CX, 372, 0, CX, 372, 78)
    g.add_color_stop_rgba(0.0, 1.0, 0.78, 0.44, 0.34)
    g.add_color_stop_rgba(1.0, 1.0, 0.60, 0.30, 0.0)
    c.set_source(g)
    c.paint()
    acc += to_np(s)[:, :, :3]

    # warm light catching the metal
    s, c = surface()
    c.set_line_cap(cairo.LINE_CAP_ROUND)
    rrect(c, CX - 66, 221.5, 132, 2.6, 1.3)       # under the cap
    c.set_source_rgba(1.0, 0.72, 0.40, 0.55)
    c.fill()
    rrect(c, CX - 66, 450.5, 132, 2.4, 1.2)       # top of the base
    c.set_source_rgba(1.0, 0.74, 0.42, 0.70)
    c.fill()
    c.rectangle(0, 150, W, 80)                     # lower part of the handle
    c.clip()
    handle_path(c)
    c.set_line_width(1.6)
    c.set_source(vgrad(150, 214, (1.0, 0.7, 0.4, 0.0), (1.0, 0.7, 0.4, 0.34)))
    c.stroke()
    acc += blur(to_np(s), 1.2)[:, :, :3]

    # the base and foot pick up a little light from above
    s, c = surface()
    rrect(c, CX - 74, 450, 148, 36, 9)
    c.set_source(vgrad(450, 474, (1.0, 0.66, 0.36, 0.16), (1.0, 0.66, 0.36, 0.0)))
    c.fill()
    c.move_to(CX - 70, 216)
    c.line_to(CX + 70, 216)
    c.curve_to(CX + 70, 196, CX + 40, 182, CX, 182)
    c.curve_to(CX - 40, 182, CX - 70, 196, CX - 70, 216)
    c.close_path()
    c.set_source(vgrad(196, 216, (1.0, 0.66, 0.36, 0.0), (1.0, 0.66, 0.36, 0.12)))
    c.fill()
    acc += to_np(s)[:, :, :3]

    # the wick holder stays dark in front of the glow
    s, c = surface()
    rrect(c, CX - 9, 420, 18, 32, 3)
    c.set_source_rgba(1, 1, 1, 1)
    c.fill()
    hold = blur(to_np(s), 0.8)[:, :, 3:4]
    acc *= 1.0 - 0.72 * hold
    return np.clip(acc, 0.0, 1.0), np.clip(flame, 0.0, 1.0)


def image_file(arr):
    h, w, ch = arr.shape
    data = np.clip(arr * 255.0 + 0.5, 0, 255).astype(np.uint8).tobytes()
    return pack(b"LIM1", struct.pack("<HHHH", w, h, ch, 0), data)


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    fonts, out = sys.argv[1], sys.argv[2]
    for name, (file, px) in FONTS.items():
        blob, nk, ah = build_font(f"{fonts}/{file}", px)
        open(f"{out}/{name}.lfn", "wb").write(blob)
        print(f"{name}.lfn  {len(blob):7d} bytes  kern pairs {nk}  atlas 1024x{ah}")
    body = lantern_body()
    light, flame = lantern_light()
    for name, arr in (("lantern_body", body), ("lantern_light", light),
                      ("lantern_flame", flame)):
        blob = image_file(arr)
        open(f"{out}/{name}.lim", "wb").write(blob)
        print(f"{name}.lim  {len(blob):7d} bytes")
    # quick look for the person running this tool
    for k, bgc in ((1.0, (16, 13, 22)), (0.4, (16, 13, 22))):
        bg = np.zeros((H, W, 3), np.float32) + np.array(bgc, np.float32) / 255.0
        comp = (body[:, :, :3] + bg * (1.0 - body[:, :, 3:4]) + light * k +
                flame * (0.72 + 0.28 * k))
        Image.fromarray((np.clip(comp, 0, 1) * 255).astype(np.uint8)).save(
            f"/tmp/lantern_preview_{int(k * 100)}.png")


if __name__ == "__main__":
    main()
