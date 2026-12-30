#!/usr/bin/env python3
"""Makes an image of the flash of an ESP32 or ESP32-C3 device from firmware packages.

Usage: mkflash.py <output> <app.zip> [<boot.zip>]

Boot loader, partition table and boot state are from boot.zip, if specified,
e.g. stock firmware. This is what a device that has been updated looks like.
"""
import json
import struct
import sys
import zipfile


def load(name):
    z = zipfile.ZipFile(name)
    manifest = next(n for n in z.namelist() if n.endswith("manifest.json"))
    parts = json.loads(z.read(manifest))["parts"]
    base = manifest[: -len("manifest.json")]
    return parts, {k: z.read(base + v["src"]) for k, v in parts.items() if v.get("src")}


def partitions(table):
    """Returns {name: (offset, size)}."""
    res = {}
    for pos in range(0, len(table), 32):
        magic, _, _, offset, size, label, _ = struct.unpack("<HBBII16sI", table[pos : pos + 32])
        if magic != 0x50AA:
            break
        res[label.rstrip(b"\0").decode()] = (offset, size)
    return res


app_parts, app = load(sys.argv[2])
boot_parts, boot = load(sys.argv[3]) if len(sys.argv) > 3 else (app_parts, app)
ptns, app_ptns = partitions(boot["pt"]), partitions(app["pt"])
if ptns != app_ptns:
    print("Note: partitions are different", ptns, app_ptns, sep="\n")
end = max(o + s for o, s in ptns.values())
flash = bytearray(b"\xff" * (0x400000 if end <= 0x400000 else 0x800000))
for offset, max_size, data in (
    (boot_parts["boot"]["addr"], 0x8000, boot["boot"]),
    (boot_parts["pt"]["addr"], 0x1000, boot["pt"]),
    (*ptns["otadata"], boot["otadata"]),
    (*ptns["app_0"], app["app"]),
    (*ptns["fs_0"], app["fs"]),
):
    if len(data) > max_size:
        sys.exit(f"{len(data)} bytes do not fit at 0x{offset:x}, there are only {max_size}")
    flash[offset : offset + len(data)] = data
with open(sys.argv[1], "wb") as f:
    f.write(flash)
