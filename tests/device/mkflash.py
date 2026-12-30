#!/usr/bin/env python3
"""Makes an image of the 4 MB flash of the ESP32 from firmware packages.

Usage: mkflash.py <output> <app.zip> [<boot.zip>]

Boot loader, partition table and boot state are from boot.zip, if specified,
e.g. stock firmware. This is what a device that has been updated looks like.
"""
import json
import sys
import zipfile


def load(name):
    z = zipfile.ZipFile(name)
    manifest = next(n for n in z.namelist() if n.endswith("manifest.json"))
    parts = json.loads(z.read(manifest))["parts"]
    base = manifest[: -len("manifest.json")]
    return {k: z.read(base + v["src"]) for k, v in parts.items() if v.get("src")}


app = load(sys.argv[2])
boot = load(sys.argv[3]) if len(sys.argv) > 3 else app
flash = bytearray(b"\xff" * 0x400000)
for offset, data in (
    (0x1000, boot["boot"]),
    (0x8000, boot["pt"]),
    (0xD000, boot["otadata"]),
    (0x10000, app["app"]),
    (0x1A0000, app["fs"]),
):
    flash[offset : offset + len(data)] = data
with open(sys.argv[1], "wb") as f:
    f.write(flash)
