#!/usr/bin/env python3
"""生成 PluginBox zip 模块的测试包，输出到 /tmp/pbtest/。"""

import os
import shutil
import struct
import zipfile
import zlib

OUT = "/tmp/pbtest"

BIG_SIZE = 200000
BIN_SIZE = 4096


def big_text(size=BIG_SIZE):
    """与 tests/test_zip.c 中的生成规则保持一致"""
    parts = []
    total = 0
    i = 0
    while total < size:
        line = ("行%06d PluginBox 压缩测试数据 abcdefghij\n" % i).encode("utf-8")
        parts.append(line)
        total += len(line)
        i += 1
    return b"".join(parts)[:size]


def bin_data(size=BIN_SIZE):
    return bytes(((i * 37 + 11) & 0xFF) for i in range(size))


def make_mixed(path):
    with zipfile.ZipFile(path, "w") as z:
        z.writestr("hello.txt", "hello zip\n", zipfile.ZIP_STORED)
        z.writestr("big.txt", big_text(), zipfile.ZIP_DEFLATED)
        z.writestr("bin.dat", bin_data(), zipfile.ZIP_DEFLATED)
        z.writestr("sub/dir/nested.txt", "nested line\n" * 50, zipfile.ZIP_DEFLATED)
        z.writestr("中文名字.txt", "中文内容测试 PluginBox\n".encode("utf-8"),
                   zipfile.ZIP_DEFLATED)
        z.writestr("empty.txt", b"", zipfile.ZIP_STORED)


def make_stored(path):
    with zipfile.ZipFile(path, "w", zipfile.ZIP_STORED) as z:
        z.writestr("a.txt", "存A\n".encode("utf-8") * 10)
        z.writestr("b.bin", bytes(((i * 7 + 3) & 0xFF) for i in range(256)))
        z.writestr("sub/c.txt", b"stored nested\n")


def add_zip64_eocd(path):
    """把普通 zip 的 EOCD 改写成 ZIP64 结构，用于验证 EOCD64 读取。"""
    data = open(path, "rb").read()
    eocd_off = data.rfind(b"PK\x05\x06")
    if eocd_off < 0 or eocd_off + 22 > len(data):
        raise RuntimeError("找不到 EOCD")
    count = struct.unpack_from("<H", data, eocd_off + 10)[0]
    cd_size = struct.unpack_from("<I", data, eocd_off + 12)[0]
    cd_off = struct.unpack_from("<I", data, eocd_off + 16)[0]
    if len(data) != eocd_off + 22:
        raise RuntimeError("EOCD 后还有数据，测试包不应带注释")

    body = data[:eocd_off]
    e64_off = len(body)
    e64 = struct.pack("<IQHHIIQQQQ", 0x06064B50, 44, 45, 45, 0, 0,
                      count, count, cd_size, cd_off)
    loc = struct.pack("<IIQI", 0x07064B50, 0, e64_off, 1)
    # 32 位字段全部写成 0xFFFF/0xFFFFFFFF，强制走 ZIP64 分支
    eocd = struct.pack("<IHHHHIIH", 0x06054B50, 0, 0, 0xFFFF, 0xFFFF,
                       0xFFFFFFFF, 0xFFFFFFFF, 0)
    assert len(e64) == 56 and len(loc) == 20 and len(eocd) == 22
    open(path, "wb").write(body + e64 + loc + eocd)


def make_zip64(path):
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED, allowZip64=True) as z:
        z.writestr("z64_1.txt", b"zip64 one\n")
        z.writestr("z64_2.txt", b"zip64 two\n" * 100)
    add_zip64_eocd(path)
    with zipfile.ZipFile(path) as z:
        names = z.namelist()
    if names != ["z64_1.txt", "z64_2.txt"]:
        raise RuntimeError("zip64 包自检失败: %r" % (names,))


def make_evil(path):
    """手工构造带路径穿越项名的 zip。"""
    entries = [
        ("../evil.txt", b"PWNED\n"),
        ("/abs.txt", b"PWNED2\n"),
        ("safe.txt", b"safe ok\n"),
    ]
    out = bytearray()
    central = bytearray()
    for name, content in entries:
        nb = name.encode("utf-8")
        crc = zlib.crc32(content) & 0xFFFFFFFF
        off = len(out)
        out += struct.pack("<IHHHHHIIIHH", 0x04034B50, 20, 0x0800, 0, 0, 0,
                           crc, len(content), len(content), len(nb), 0)
        out += nb + content
        central += struct.pack("<IHHHHHHIIIHHHHHII", 0x02014B50, 20, 20, 0x0800,
                               0, 0, 0, crc, len(content), len(content),
                               len(nb), 0, 0, 0, 0, 0, off)
        central += nb
    cd_off = len(out)
    out += central
    out += struct.pack("<IHHHHIIH", 0x06054B50, 0, 0, len(entries), len(entries),
                       len(central), cd_off, 0)
    open(path, "wb").write(out)


def main():
    shutil.rmtree(OUT, ignore_errors=True)
    os.makedirs(OUT, exist_ok=True)

    make_mixed(os.path.join(OUT, "mixed.zip"))
    make_zip64(os.path.join(OUT, "zip64.zip"))
    make_stored(os.path.join(OUT, "stored.zip"))
    make_evil(os.path.join(OUT, "evil.zip"))

    with open(os.path.join(OUT, "notzip.bin"), "wb") as f:
        f.write(b"NOTZIP\x00\x01\x02")

    for name in ("mixed.zip", "zip64.zip", "stored.zip", "evil.zip"):
        p = os.path.join(OUT, name)
        with zipfile.ZipFile(p) as z:
            info = ", ".join("%s[%d]" % (i.filename, i.compress_type)
                             for i in z.infolist())
        print("生成 %-11s %6d 字节  项: %s" % (name, os.path.getsize(p), info))


if __name__ == "__main__":
    main()
