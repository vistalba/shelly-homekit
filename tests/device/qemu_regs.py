#!/usr/bin/env python3
"""Shows registers of the CPU in QEMU, with names of functions.

Usage: qemu_regs.py monitor_socket firmware.elf
"""
import bisect, re, socket, subprocess, sys, time

s = socket.socket(socket.AF_UNIX)
s.settimeout(5)
s.connect(sys.argv[1])
time.sleep(0.3)
s.recv(65536)


def monitor(cmd):
    s.send(cmd.encode() + b"\n")
    time.sleep(0.5)
    return s.recv(1 << 20).decode("latin1")


regs = monitor("info registers")
syms = []
for line in subprocess.run(["nm", "-C", sys.argv[2]], capture_output=True, text=True).stdout.splitlines():
    m = re.match(r"([0-9a-f]{8}) [tTwW] (.*)", line)
    if m:
        syms.append((int(m[1], 16), m[2]))
syms.sort()
for name, val in re.findall(r"\b([A-Z][A-Z0-9_]*)\s*=\s*([0-9a-f]{8})\b", regs):
    v = int(val, 16)
    # Return addresses have size of the register window in the upper bits.
    a = (v & 0x3FFFFFFF) | 0x40000000
    where = ""
    if name in ("PC", "A00", "AR00", "EXCSAVE1") or name.startswith("EPC"):
        i = bisect.bisect(syms, (a, "~")) - 1
        if v and i >= 0 and a - syms[i][0] < 0x4000:
            where = f" {syms[i][1]}+0x{a - syms[i][0]:x}"
    print(f"{name}={val}{where}", end="\n" if where else " ")
for name, val in re.findall(r"\b(pc|mepc|x1/ra)\s+([0-9a-f]{8})\b", regs):  # RISC-V
    a = int(val, 16)
    i = bisect.bisect(syms, (a, "~")) - 1
    print(f"{name}={val}" + (f" {syms[i][1]}+0x{a - syms[i][0]:x}" if i >= 0 else ""))
if "mstatus" in regs:  # ESP32-C3: is the interrupt of the timer active, and does the CPU accept it?
    mstatus = int(re.search(r"\bmstatus\s+([0-9a-f]+)", regs)[1], 16)
    vals = [int(re.search(r": 0x([0-9a-f]+)", monitor(f"xp /1wx {a}"))[1], 16) for a in ("0x60023070", "0x600c2194")]
    print(f"timer: active={vals[0] & 7:x} enabled={mstatus >> 3 & 1} threshold={vals[1]}")
print()
