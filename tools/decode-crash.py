#!/usr/bin/env python3
"""Shows names of the functions for the addresses in a crash report.

Usage: decode-crash.py report.txt symbols

The report is in the web interface under "Settings" -> "Log". Symbols must
belong to the same version and model: shelly-homekit-<model>.sym.gz from
symbols.tar of the release, or the .elf file of an own build.
"""
import bisect
import gzip
import re
import subprocess
import sys


def load(fn):
    if fn.endswith(".gz"):
        with gzip.open(fn, "rt") as f:
            lines = f.readlines()
    else:
        lines = subprocess.run(["nm", "-nC", fn], capture_output=True, text=True, check=True).stdout.splitlines()
    syms = []
    for line in lines:
        m = re.match(r"([0-9a-f]{8}) [tTwW] (.*)", line)
        if m:
            syms.append((int(m[1], 16), m[2]))
    return sorted(syms)


def name(syms, addr):
    i = bisect.bisect(syms, (addr, "\x7f")) - 1
    if addr < 0x40000000 or i < 0 or addr - syms[i][0] > 0x4000:
        return "?"
    return f"{syms[i][1]} + {addr - syms[i][0]:#x}"


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    syms = load(sys.argv[2])
    with open(sys.argv[1]) as f:
        for line in f:
            print(line.rstrip())
            if line.startswith(("PC:", "Backtrace:")):
                for a in re.findall(r"0x(4[0-9a-f]{7})", line):
                    print(f"  0x{a} {name(syms, int(a, 16))}")


if __name__ == "__main__":
    main()
