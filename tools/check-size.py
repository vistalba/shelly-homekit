#!/usr/bin/env python3
"""Checks if the firmware fits into its part of the flash on ESP8266 (first generation devices).

Usage: tools/check-size.py build_<model>/fw.zip [minimum number of free bytes]

The build does not notice if it is too big, but devices reject such an update ("Bounds check failed").
"""
import json
import sys
import zipfile

z = zipfile.ZipFile(sys.argv[1])
minimum = int(sys.argv[2]) if len(sys.argv) > 2 else 0
m = json.loads(z.read(next(n for n in z.namelist() if n.endswith("manifest.json"))))
fw = m["parts"]["fw"]
used = [p[a] for p in m["parts"].values() for a in ("addr", "addr1") if a in p]
# Up to whatever comes next, code can only be used within 1 MB.
free = min(min([a for a in used if a > start] + [(start | 0xFFFFF) + 1]) - start
           for start in (fw["addr"], fw["addr1"])) - fw["size"]
print(f"{m['name']}: {fw['size']} bytes, free: {free}, required: {minimum}")
if free < minimum:
    sys.exit("Firmware is too big")
