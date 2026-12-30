#!/usr/bin/env python3
"""Checks how much RAM is left on ESP8266 (first generation devices) after static data.

Usage: tools/check-ram.py build_<model>/objs/<app>.elf [minimum number of bytes]

These devices have 80 KB for data, everything that is not used by static variables is heap. WiFi, the
web server and HomeKit connections (about 3 KB each) need it.
"""
import struct
import sys

HEAP_END = 0x3FFFC000


def symbols(path):
    data = open(path, "rb").read()
    assert data[:5] == b"\x7fELF\1", "not a 32 bit ELF file"
    off, size, num = struct.unpack_from("<I", data, 32)[0], *struct.unpack_from("<HH", data, 46)
    sections = [struct.unpack_from("<10I", data, off + i * size) for i in range(num)]
    for s in sections:
        if s[1] != 2:  # SHT_SYMTAB
            continue
        names = sections[s[6]][4]
        for o in range(s[4], s[4] + s[5], 16):
            name, value, length, info, _, _ = struct.unpack_from("<IIIBBH", data, o)
            yield data[names + name : data.index(0, names + name)].decode(), value, length, info & 15


syms = list(symbols(sys.argv[1]))
minimum = int(sys.argv[2]) if len(sys.argv) > 2 else 0
start = next(v for n, v, _, _ in syms if n == "_heap_start")
free = HEAP_END - start
print(f"Static data: {start - 0x3FFE8000} bytes, left for heap: {free}, required: {minimum}")
print("Largest:")
for n, v, length, t in sorted(syms, key=lambda s: -s[2]):
    if t == 1 and 0x3FFE8000 <= v < HEAP_END and length >= 512:
        print(f"  {length:6} {n}")
if free < minimum:
    sys.exit("Not enough RAM")
