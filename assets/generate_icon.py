"""Generate a crisp, original multi-resolution classic Notepad .ico file.

Uses only the Python standard library (struct + zlib).
Outputs 16, 24, 32, 48 px as 32-bit BGRA DIB entries and 256 px as a PNG entry
for maximum Win32 and Windows 11 Explorer / Taskbar compatibility.
"""

from __future__ import annotations

import math
import os
import struct
import zlib


def clamp(v: float, lo: float = 0.0, hi: float = 1.0) -> float:
    return lo if v < lo else (hi if v > hi else v)


def lerp(a: float, b: float, t: float) -> float:
    return a + (b - a) * t


def blend(dst: tuple[float, float, float, float], src: tuple[float, float, float, float]) -> tuple[float, float, float, float]:
    sr, sg, sb, sa = src
    dr, dg, db, da = dst
    out_a = sa + da * (1.0 - sa)
    if out_a <= 1e-6:
        return (0.0, 0.0, 0.0, 0.0)
    out_r = (sr * sa + dr * da * (1.0 - sa)) / out_a
    out_g = (sg * sa + dg * da * (1.0 - sa)) / out_a
    out_b = (sb * sa + db * da * (1.0 - sa)) / out_a
    return (out_r, out_g, out_b, out_a)


def rounded_rect_sdf(x: float, y: float, x0: float, y0: float, x1: float, y1: float, r: float) -> float:
    cx = (x0 + x1) * 0.5
    cy = (y0 + y1) * 0.5
    hx = (x1 - x0) * 0.5 - r
    hy = (y1 - y0) * 0.5 - r
    dx = abs(x - cx) - hx
    dy = abs(y - cy) - hy
    outside = math.hypot(max(dx, 0.0), max(dy, 0.0))
    inside = min(max(dx, dy), 0.0)
    return outside + inside - r


def sample_pixel(u: float, v: float, size: int) -> tuple[float, float, float, float]:
    """Evaluate icon color at normalized coordinates u, v in [0, 1]."""
    px = (0.0, 0.0, 0.0, 0.0)
    aa = 1.2 / max(size, 16)

    # Geometry constants (classic Win7/10 spiral-bound blue-top lined notepad)
    left = 0.14
    right = 0.86
    top = 0.16
    bottom = 0.92
    radius = 0.045
    header_bottom = 0.30
    fold_size = 0.17

    # 1. Soft drop shadow
    sd_shadow = rounded_rect_sdf(u, v - 0.022, left + 0.01, top + 0.02, right + 0.015, bottom + 0.015, radius)
    if sd_shadow < 0.06:
        sh_a = clamp(1.0 - (sd_shadow + 0.01) / 0.07) * 0.24
        px = blend(px, (0.04, 0.09, 0.14, sh_a))

    # 2. Main page body (clipped at bottom-right diagonal fold)
    sd_page = rounded_rect_sdf(u, v, left, top, right, bottom, radius)
    fold_x = right - fold_size
    fold_y = bottom - fold_size
    # Diagonal line: (u - fold_x) + (v - fold_y) <= fold_size
    sd_fold_clip = ((u - fold_x) + (v - fold_y) - fold_size) * 0.70710678
    sd_body = max(sd_page, sd_fold_clip)

    if sd_body < aa:
        cov = clamp(0.5 - sd_body / aa)
        # Subtle warm-white paper vertical gradient
        t = clamp((v - header_bottom) / (bottom - header_bottom))
        r = lerp(0.99, 0.92, t)
        g = lerp(0.995, 0.945, t)
        b = lerp(1.0, 0.965, t)

        # Classic subtle horizontal notebook lines
        if v > header_bottom + 0.05 and v < bottom - 0.06 and u > left + 0.08 and u < right - 0.08:
            # 6 crisp ruled lines on >=24px, 4 on 16px
            line_count = 4 if size <= 18 else 6
            start_y = header_bottom + 0.095
            end_y = bottom - 0.115
            spacing = (end_y - start_y) / max(line_count - 1, 1)
            line_thick = max(0.013, 0.9 / size)
            for i in range(line_count):
                ly = start_y + i * spacing
                # Avoid overlapping folded corner on bottom lines
                line_right = right - 0.09
                if ly > fold_y - 0.02:
                    line_right = min(line_right, fold_x - 0.02)
                if u <= line_right and abs(v - ly) < line_thick:
                    lcov = clamp(1.0 - abs(v - ly) / line_thick) * 0.65
                    r = lerp(r, 0.62, lcov)
                    g = lerp(g, 0.74, lcov)
                    b = lerp(b, 0.84, lcov)

        # Teal/cerulean header band (iconic classic Notepad blue-teal top cover)
        if v < header_bottom + aa:
            hcov = clamp((header_bottom - v) / aa + 0.5)
            ht = clamp((v - top) / (header_bottom - top))
            hr = lerp(0.15, 0.08, ht)
            hg = lerp(0.62, 0.45, ht)
            hb = lerp(0.76, 0.62, ht)
            r = lerp(r, hr, hcov)
            g = lerp(g, hg, hcov)
            b = lerp(b, hb, hcov)

        # Thin bottom shadow edge right beneath header band
        if abs(v - (header_bottom + 0.012)) < 0.015:
            scov = (1.0 - abs(v - (header_bottom + 0.012)) / 0.015) * 0.25
            r = lerp(r, 0.05, scov)
            g = lerp(g, 0.25, scov)
            b = lerp(b, 0.35, scov)

        # Crisp border around the page
        border_w = max(0.022, 1.15 / size)
        if sd_body > -border_w:
            bcov = clamp((sd_body + border_w) / (aa * 1.1))
            if v < header_bottom:
                br, bg, bb = 0.05, 0.31, 0.45
            else:
                br, bg, bb = 0.44, 0.55, 0.65
            r = lerp(r, br, bcov)
            g = lerp(g, bg, bcov)
            b = lerp(b, bb, bcov)

        px = blend(px, (r, g, b, cov))

    # 3. Folded bottom-right page curl triangle
    if u >= fold_x - aa and v >= fold_y - aa and sd_fold_clip <= aa:
        # Triangle corners: (fold_x, bottom), (right, fold_y), (fold_x, fold_y)
        sd_tri = max(fold_x - u, fold_y - v, sd_fold_clip)
        if sd_tri < aa:
            tcov = clamp(0.5 - sd_tri / aa)
            ft = clamp(((u - fold_x) + (v - fold_y)) / fold_size)
            fr = lerp(0.95, 0.77, ft)
            fg = lerp(0.97, 0.84, ft)
            fb = lerp(0.99, 0.90, ft)
            border_w = max(0.018, 1.0 / size)
            if sd_tri > -border_w:
                bcov = clamp((sd_tri + border_w) / (aa * 1.1))
                fr = lerp(fr, 0.44, bcov)
                fg = lerp(fg, 0.55, bcov)
                fb = lerp(fb, 0.65, bcov)
            px = blend(px, (fr, fg, fb, tcov))

    # 4. Spiral binding rings along the top edge (iconic classic Notepad detail!)
    ring_count = 4 if size <= 20 else 5
    ring_start = left + 0.11
    ring_end = right - 0.11
    ring_half_w = 0.032 if size <= 20 else 0.026
    ring_top = 0.075
    ring_bot = top + 0.075

    for i in range(ring_count):
        rx = lerp(ring_start, ring_end, i / max(ring_count - 1, 1))
        # Dark hole punched into teal header
        hd = math.hypot((u - rx) * 1.0, (v - (top + 0.075)) * 1.0) - (ring_half_w * 1.15)
        if hd < aa:
            hcov = clamp(0.5 - hd / aa)
            px = blend(px, (0.04, 0.22, 0.32, hcov * 0.95))

        # Metallic ring loop
        sd_ring = rounded_rect_sdf(u, v, rx - ring_half_w, ring_top, rx + ring_half_w, ring_bot, ring_half_w * 0.95)
        if sd_ring < aa:
            rcov = clamp(0.5 - sd_ring / aa)
            # Cylindrical metallic shading across ring width
            nx = clamp((u - (rx - ring_half_w)) / (2.0 * ring_half_w))
            shine = 1.0 - abs(nx - 0.35) * 1.7
            shine = clamp(shine)
            rr = lerp(0.50, 0.95, shine)
            rg = lerp(0.58, 0.97, shine)
            rb = lerp(0.66, 0.99, shine)
            border_w = max(0.011, 0.7 / size)
            if sd_ring > -border_w:
                bcov = clamp((sd_ring + border_w) / (aa * 1.1))
                rr = lerp(rr, 0.22, bcov)
                rg = lerp(rg, 0.30, bcov)
                rb = lerp(rb, 0.38, bcov)
            px = blend(px, (rr, rg, rb, rcov))

    return px


def render_image(size: int) -> list[tuple[int, int, int, int]]:
    """Render size x size RGBA image with 3x3 supersampling."""
    ss = 3 if size <= 64 else 2
    pixels: list[tuple[int, int, int, int]] = []
    inv_size = 1.0 / size
    inv_ss = 1.0 / ss
    inv_n = 1.0 / (ss * ss)

    for y in range(size):
        for x in range(size):
            ar = ag = ab = aa = 0.0
            for sy in range(ss):
                v = (y + (sy + 0.5) * inv_ss) * inv_size
                for sx in range(ss):
                    u = (x + (sx + 0.5) * inv_ss) * inv_size
                    r, g, b, a = sample_pixel(u, v, size)
                    ar += r * a
                    ag += g * a
                    ab += b * a
                    aa += a
            aa *= inv_n
            if aa > 1e-6:
                r = clamp((ar * inv_n) / aa)
                g = clamp((ag * inv_n) / aa)
                b = clamp((ab * inv_n) / aa)
            else:
                r = g = b = 0.0
            pixels.append((
                int(round(r * 255)),
                int(round(g * 255)),
                int(round(b * 255)),
                int(round(clamp(aa) * 255)),
            ))
    return pixels


def encode_png(size: int, pixels: list[tuple[int, int, int, int]]) -> bytes:
    def chunk(tag: bytes, data: bytes) -> bytes:
        crc = zlib.crc32(tag + data) & 0xFFFFFFFF
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", crc)

    raw = bytearray()
    for y in range(size):
        raw.append(0)  # Filter type 0 (None)
        row = pixels[y * size : (y + 1) * size]
        for r, g, b, a in row:
            raw.extend((r, g, b, a))

    ihdr = struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0)
    return (
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", ihdr)
        + chunk(b"IDAT", zlib.compress(bytes(raw), level=9))
        + chunk(b"IEND", b"")
    )


def encode_dib_32(size: int, pixels: list[tuple[int, int, int, int]]) -> bytes:
    """Encode 32-bit BGRA ICO DIB (bottom-up XOR bitmap + 1-bit AND mask)."""
    and_stride = ((size + 31) // 32) * 4
    xor_size = size * size * 4
    and_size = and_stride * size

    header = struct.pack(
        "<IIIHHIIIIII",
        40,              # biSize
        size,            # biWidth
        size * 2,        # biHeight (XOR + AND)
        1,               # biPlanes
        32,              # biBitCount
        0,               # biCompression (BI_RGB)
        xor_size + and_size,
        0, 0, 0, 0,
    )

    xor_data = bytearray()
    and_data = bytearray()
    for y in range(size - 1, -1, -1):
        row = pixels[y * size : (y + 1) * size]
        mask_row = bytearray(and_stride)
        for x, (r, g, b, a) in enumerate(row):
            xor_data.extend((b, g, r, a))
            if a < 16:
                mask_row[x // 8] |= 0x80 >> (x % 8)
        and_data.extend(mask_row)

    return header + bytes(xor_data) + bytes(and_data)


def write_ico(out_path: str) -> None:
    sizes = [16, 24, 32, 48, 256]
    entries: list[tuple[int, bytes]] = []
    for sz in sizes:
        px = render_image(sz)
        data = encode_png(sz, px) if sz == 256 else encode_dib_32(sz, px)
        entries.append((sz, data))

    header = struct.pack("<HHH", 0, 1, len(entries))
    offset = 6 + 16 * len(entries)
    dir_entries = bytearray()
    blobs = bytearray()

    for sz, data in entries:
        w = 0 if sz == 256 else sz
        h = 0 if sz == 256 else sz
        dir_entries.extend(struct.pack("<BBBBHHII", w, h, 0, 0, 1, 32, len(data), offset))
        blobs.extend(data)
        offset += len(data)

    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    with open(out_path, "wb") as f:
        f.write(header)
        f.write(dir_entries)
        f.write(blobs)


if __name__ == "__main__":
    script_dir = os.path.dirname(os.path.abspath(__file__))
    out = os.path.join(script_dir, "notepad_classic.ico")
    write_ico(out)
    print(f"Generated {out} ({os.path.getsize(out)} bytes)")
