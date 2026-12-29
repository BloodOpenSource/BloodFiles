"""Generate the BloodFiles app icon (assets/bloodfiles.ico + assets/bloodfiles.png).

Pure Python (zlib + struct): draws a rounded blue tile with a white folder glyph at
4x supersampling, encodes PNGs at 16/32/48/256 px and packs a multi-resolution ICO.
"""
import math
import os
import struct
import zlib


def png_bytes(width, height, rgba):
    raw = bytearray()
    stride = width * 4
    for y in range(height):
        raw.append(0)
        raw.extend(rgba[y * stride:(y + 1) * stride])

    def chunk(tag, data):
        c = struct.pack(">I", len(data)) + tag + data
        return c + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr)
            + chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b""))


def inside_round_rect(x, y, w, h, r):
    if x < 0 or y < 0 or x > w or y > h:
        return False
    cx = min(max(x, r), w - r)
    cy = min(max(y, r), h - r)
    dx = x - cx
    dy = y - cy
    return dx * dx + dy * dy <= r * r


def render(size):
    ss = 4
    n = size * ss
    buf = bytearray(size * size * 4)
    for py in range(size):
        for px in range(size):
            r_acc = g_acc = b_acc = a_acc = 0.0
            for sy in range(ss):
                for sx in range(ss):
                    x = (px * ss + sx + 0.5) / ss
                    y = (py * ss + sy + 0.5) / ss
                    u = x / size
                    v = y / size
                    r = g = b = a = 0.0
                    if inside_round_rect(x, y, size, size, size * 0.22):
                        # Vertical blue gradient (WinUI accent -> deeper blue).
                        t = v
                        r, g, b, a = 0x00 + (0x00 - 0x00) * t, 0x78 + (0x4A - 0x78) * t, 0xD4 + (0xB8 - 0xD4) * t, 1.0
                        # Soft highlight at top-left.
                        hi = max(0.0, 1.0 - math.hypot(u - 0.25, v - 0.18) / 0.65)
                        r += 0.16 * hi
                        g += 0.16 * hi
                        b += 0.12 * hi
                        # Folder glyph: back tab + front body.
                        tab = (0.20 <= u <= 0.56) and (0.27 <= v <= 0.37)
                        body = (0.18 <= u <= 0.82) and (0.35 <= v <= 0.72)
                        if tab or body:
                            # Slight warm white and subtle bottom shade.
                            shade = 0.90 + 0.10 * (1.0 - (v - 0.35) / 0.37)
                            r, g, b = 0.98 * shade, 0.99 * shade, 1.0 * shade
                            a = 1.0
                        if body and 0.42 <= v <= 0.46 and 0.18 <= u <= 0.82:
                            r, g, b = 0.86, 0.93, 1.0
                    r_acc += r
                    g_acc += g
                    b_acc += b
                    a_acc += a
            inv = 1.0 / (ss * ss)
            a = a_acc * inv
            if a > 0.0:
                r = min(1.0, r_acc * inv / a)
                g = min(1.0, g_acc * inv / a)
                b = min(1.0, b_acc * inv / a)
            i = (py * size + px) * 4
            buf[i] = int(max(0.0, min(1.0, r)) * 255 + 0.5)
            buf[i + 1] = int(max(0.0, min(1.0, g)) * 255 + 0.5)
            buf[i + 2] = int(max(0.0, min(1.0, b)) * 255 + 0.5)
            buf[i + 3] = int(max(0.0, min(1.0, a)) * 255 + 0.5)
    return bytes(buf)


def main():
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    assets = os.path.join(root, "assets")
    os.makedirs(assets, exist_ok=True)
    sizes = [16, 32, 48, 256]
    images = []
    for size in sizes:
        rgba = render(size)
        images.append((size, png_bytes(size, size, rgba)))
    with open(os.path.join(assets, "bloodfiles.png"), "wb") as f:
        f.write(images[-1][1])
    header = struct.pack("<HHH", 0, 1, len(images))
    offset = 6 + 16 * len(images)
    entries = b""
    data = b""
    for size, png in images:
        dim = 0 if size >= 256 else size
        entries += struct.pack("<BBBBHHII", dim, dim, 0, 0, 1, 32, len(png), offset)
        data += png
        offset += len(png)
    with open(os.path.join(assets, "bloodfiles.ico"), "wb") as f:
        f.write(header + entries + data)
    print("wrote assets/bloodfiles.ico and assets/bloodfiles.png")


if __name__ == "__main__":
    main()
