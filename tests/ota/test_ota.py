#!/usr/bin/env python3
"""
Tests of the ESP8266 update code with real packages.

Usage: test_ota.py <test_ota binary> <package.zip> [<package.zip> ...]
"""
import hashlib, io, json, os, struct, subprocess, sys, tempfile, zipfile

BIN, PKGS = sys.argv[1], sys.argv[2:]
failed = 0


def check(name, cond, info=""):
    global failed
    failed += not cond
    print("PASS" if cond else "FAIL", name, "" if cond else info)


def run(data, flash_kb, slot, fw, fs, chunk=1024):
    with tempfile.TemporaryDirectory() as d:
        open(f"{d}/u.zip", "wb").write(data)
        p = subprocess.run([BIN, f"{d}/u.zip", str(flash_kb), str(slot), hex(fw[0]), hex(fw[1]),
                            hex(fs[0]), hex(fs[1]), str(chunk), f"{d}/flash"],
                           capture_output=True, text=True, timeout=60)
        if p.returncode != 0:
            return {"crash": p.stdout[-500:] + p.stderr[-3000:]}, b""
        lines = p.stdout.splitlines()
        res = json.loads(lines[-1])
        res["log"] = lines[:-1]
        return res, open(f"{d}/flash", "rb").read()


def rezip(z, change_manifest=None, change_files=None, drop=()):
    out = io.BytesIO()
    prefix = os.path.commonprefix(z.namelist()) if "manifest.json" not in z.namelist() else ""
    with zipfile.ZipFile(out, "w", zipfile.ZIP_STORED) as o:
        for n in z.namelist():
            d = z.read(n)
            if os.path.basename(n) == "manifest.json" and change_manifest:
                m = json.loads(d)
                change_manifest(m)
                d = json.dumps(m, indent=2).encode()
            if change_files and os.path.basename(n) in change_files:
                d = change_files[os.path.basename(n)](d)
            if os.path.basename(n) not in drop:
                o.writestr(n, d)
    return out.getvalue()


for pkg in PKGS:
    print("===", os.path.basename(pkg))
    data = open(pkg, "rb").read()
    z = zipfile.ZipFile(pkg)
    names = {os.path.basename(n): n for n in z.namelist()}
    m = json.loads(z.read(names["manifest.json"]))
    fw, fs = m["parts"]["fw"], m["parts"]["fs"]
    fwd, fsd = z.read(names[fw["src"]]), z.read(names[fs["src"]])
    slots = [((fw["addr"], fw["size"]), (fs["addr"], fs["size"])),
             ((fw["addr1"], fw["size"]), (fs["addr1"], fs["size"]))]
    # Shelly Plug has 4 MB.
    flash_kb = 2048 if max(fw["addr1"], fs["addr1"]) < 0x200000 else 4096
    for cur in (0, 1):
        nfw, nfs = slots[1 - cur]
        for chunk in (1024, 1, 1460, 777, 5000)[: (5 if cur == 0 else 1)]:
            if chunk == 1:
                chunk = 13
            r, fl = run(data, flash_kb, cur, *slots[cur], chunk=chunk)
            ok = (r.get("result") == 1 and r["restarts"] == 1 and r["violations"] == 0 and r["rom"] == 1 - cur
                  and (r["fw"], r["fw_size"], r["fs"], r["fs_size"]) == (*nfw, *nfs) and r["first"] == 1
                  and fl[nfw[0]:nfw[0] + len(fwd)] == fwd and fl[nfs[0]:nfs[0] + len(fsd)] == fsd)
            check(f"update from slot {cur}, chunks of {chunk}", ok, r)

    def rejected(name, d, cur=0, slot=None):
        r, _ = run(d, flash_kb, cur, *(slot or slots[cur]))
        check(f"rejected: {name} ({r.get('msg')})",
              r.get("done") == 1 and r["result"] <= 0 and r["restarts"] == 0 and r["violations"] == 0 and r["fw"] in (0, 0x8000)
              and r["first"] == 0, r)

    pos = data.find(fwd[1000:1032])
    rejected("corrupted firmware", data[:pos] + bytes([data[pos] ^ 1]) + data[pos + 1:])
    rejected("corrupted firmware, valid CRC", rezip(z, change_files={fw["src"]: lambda d: d[:5000] + b"x" + d[5001:]}))
    rejected("corrupted fs, valid CRC", rezip(z, change_files={fs["src"]: lambda d: d[:-1] + bytes([d[-1] ^ 1])}))
    rejected("truncated", data[: len(data) // 2])
    rejected("not a package", b"<html>" * 1000)
    rejected("empty", b"")
    rejected("no fs", rezip(z, drop=(fs["src"],)))
    rejected("no firmware", rezip(z, drop=(fw["src"],)))
    rejected("other platform", rezip(z, lambda m: m.update(platform="esp32")))

    def addr(part, key, val):
        return rezip(z, lambda m: m["parts"][part].update({key: val}))

    rejected("overwrites running firmware", addr("fw", "addr1", 0x10000))
    rejected("overwrites running fs", addr("fw", "addr1", fs["addr"]))
    rejected("overwrites boot loader", addr("fs", "addr1", 0x1000))
    rejected("overwrites system params", addr("fs", "addr1", flash_kb * 1024 - 0x4000 - 0x3f000))
    rejected("beyond the end of flash", addr("fw", "addr1", flash_kb * 1024 - 0x10000))
    rejected("overflow", addr("fw", "addr1", 0xfffff000))
    # 4 MB flash and slot layout that is not ours, like in some stock versions.
    r, fl = run(data, 4096, 0, (0x8000, 0x90000), (0xbb000, 0x40000))
    check("update on 4 MB flash", r.get("result") == 1 and fl[fw["addr1"]:fw["addr1"] + len(fwd)] == fwd, r)

print("FAILED" if failed else "ALL OK")
sys.exit(failed != 0)
