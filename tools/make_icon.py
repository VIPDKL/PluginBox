#!/usr/bin/env python3
"""生成应用图标 ico，多尺寸 PNG 打包，无第三方依赖"""
import struct
import sys
import zlib


def png_chunk(tag, data):
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)


def encode_png(w, h, rgba):
    raw = bytearray()
    for y in range(h):
        raw.append(0)
        raw += rgba[y * w * 4:(y + 1) * w * 4]
    return (b"\x89PNG\r\n\x1a\n"
            + png_chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
            + png_chunk(b"IDAT", zlib.compress(bytes(raw), 9))
            + png_chunk(b"IEND", b""))


def lerp(a, b, t):
    return a + (b - a) * t


def inside_round_rect(x, y, x0, y0, x1, y1, r):
    if x < x0 or x > x1 or y < y0 or y > y1:
        return False
    cx = min(max(x, x0 + r), x1 - r)
    cy = min(max(y, y0 + r), y1 - r)
    dx = x - cx
    dy = y - cy
    return dx * dx + dy * dy <= r * r


def dist_seg(px, py, ax, ay, bx, by):
    vx = bx - ax
    vy = by - ay
    wx = px - ax
    wy = py - ay
    l2 = vx * vx + vy * vy
    t = 0.0 if l2 == 0 else max(0.0, min(1.0, (wx * vx + wy * vy) / l2))
    dx = px - (ax + t * vx)
    dy = py - (ay + t * vy)
    return (dx * dx + dy * dy) ** 0.5


def render(size, ss=4):
    w = size * ss
    buf = bytearray(w * w * 4)
    r = size * 0.24 * ss
    x0, y0, x1, y1 = 0.5 * ss, 0.5 * ss, (size - 0.5) * ss, (size - 0.5) * ss
    # 主体颜色
    top = (47, 123, 255)
    bot = (108, 168, 255)
    # 盒子线条几何，单位化坐标
    cxl = size * 0.5
    cyl = size * 0.55
    hw = size * 0.26
    hh = size * 0.17
    thick = max(1.6, size * 0.062)
    for py in range(w):
        for px in range(w):
            fx = px / ss
            fy = py / ss
            o = (py * w + px) * 4
            if not inside_round_rect(fx, fy, 0.5, 0.5, size - 0.5, size - 0.5, size * 0.24):
                continue
            t = (fy - 0.5) / max(1.0, size - 1.0)
            cr = lerp(top[0], bot[0], t)
            cg = lerp(top[1], bot[1], t)
            cb = lerp(top[2], bot[2], t)
            # 顶部高光
            gloss = max(0.0, 1.0 - (fy / (size * 0.45)))
            cr = min(255, cr + 26 * gloss)
            cg = min(255, cg + 26 * gloss)
            cb = min(255, cb + 20 * gloss)
            buf[o] = int(cr)
            buf[o + 1] = int(cg)
            buf[o + 2] = int(cb)
            buf[o + 3] = 255
            # 立方体：顶面菱形与三条竖线，白色
            lw = thick * 0.5
            d = 1e9
            # 顶面菱形四条边
            d = min(d, dist_seg(fx, fy, cxl, cyl - hh, cxl + hw, cyl - hh * 0.5))
            d = min(d, dist_seg(fx, fy, cxl + hw, cyl - hh * 0.5, cxl, cyl))
            d = min(d, dist_seg(fx, fy, cxl, cyl, cxl - hw, cyl - hh * 0.5))
            d = min(d, dist_seg(fx, fy, cxl - hw, cyl - hh * 0.5, cxl, cyl - hh))
            # 三条竖边
            d = min(d, dist_seg(fx, fy, cxl, cyl, cxl, cyl + hh * 1.05))
            d = min(d, dist_seg(fx, fy, cxl + hw, cyl - hh * 0.5, cxl + hw, cyl + hh * 0.45))
            d = min(d, dist_seg(fx, fy, cxl - hw, cyl - hh * 0.5, cxl - hw, cyl + hh * 0.45))
            # 底部两条边
            d = min(d, dist_seg(fx, fy, cxl, cyl + hh * 1.05, cxl + hw, cyl + hh * 0.45))
            d = min(d, dist_seg(fx, fy, cxl, cyl + hh * 1.05, cxl - hw, cyl + hh * 0.45))
            if d <= lw:
                cov = min(1.0, (lw - d) + 0.5)
                buf[o] = int(lerp(buf[o], 255, cov))
                buf[o + 1] = int(lerp(buf[o + 1], 255, cov))
                buf[o + 2] = int(lerp(buf[o + 2], 255, cov))
    # 降采样
    out = bytearray(size * size * 4)
    n = ss * ss
    for y in range(size):
        for x in range(size):
            sr = sg = sb = sa = 0
            for dy in range(ss):
                for dx in range(ss):
                    o = ((y * ss + dy) * w + (x * ss + dx)) * 4
                    sr += buf[o]
                    sg += buf[o + 1]
                    sb += buf[o + 2]
                    sa += buf[o + 3]
            o = (y * size + x) * 4
            out[o] = sr // n
            out[o + 1] = sg // n
            out[o + 2] = sb // n
            out[o + 3] = sa // n
    return encode_png(size, size, out)


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "src/res/icon.ico"
    sizes = [16, 24, 32, 48, 64, 128, 256]
    images = []
    for s in sizes:
        images.append((s, render(s, ss=4 if s <= 64 else 2)))
    header = struct.pack("<HHH", 0, 1, len(images))
    offset = 6 + 16 * len(images)
    dirs = b""
    data = b""
    for s, png in images:
        b = 0 if s >= 256 else s
        dirs += struct.pack("<BBBBHHII", b, b, 0, 0, 1, 32, len(png), offset)
        offset += len(png)
        data += png
    with open(path, "wb") as f:
        f.write(header + dirs + data)
    print("icon written", path, len(header + dirs + data), "bytes")


if __name__ == "__main__":
    main()
