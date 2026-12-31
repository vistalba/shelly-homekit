#!/usr/bin/env python3
"""Tests of the ESP32 firmware running in the emulator, see run-esp32.sh.

Covers pairing, control of outputs, update via the web interface, automatic
revert if the new version does not work and going back to stock firmware.

Usage: test_esp32.py <url> <serial log> <fw.zip> <broken.zip> [stock.zip]

broken.zip is a build that crashes at start (QEMU_CRASH=1).
"""
import asyncio
import base64
import glob
import hashlib
import http.server
import json
import os
import re
import ssl
import subprocess
import sys
import threading
import time
import zipfile

import requests
import srp_fix  # noqa: F401
from aiohomekit import Controller
from aiohomekit.exceptions import AccessoryDisconnectedError
from zeroconf.asyncio import AsyncServiceBrowser, AsyncZeroconf

URL = sys.argv[1].rstrip("/")
LOG, FW, BROKEN = sys.argv[2:5]
STOCK = sys.argv[5] if len(sys.argv) > 5 else None
ON = "00000025-0000-1000-8000-0026BB765291"
CODE = "111-22-333"
failed = False


def check(name, cond, info=""):
    global failed
    failed |= not cond
    print("PASS" if cond else "FAIL", name, "" if cond else info, flush=True)


def rpc(method, args=None, timeout=20):
    r = requests.post(f"{URL}/rpc/{method}", json=args or {}, timeout=timeout)
    r.raise_for_status()
    return r.json()


def log():
    with open(LOG, errors="replace") as f:
        return f.read()


def boots():
    return re.findall(r"Boot partition: (\w+)", log())


async def wait_for(func, timeout, what):
    end = time.time() + timeout
    while time.time() < end:
        try:
            res = func()
            if res:
                return res
        except requests.RequestException:
            pass
        await asyncio.sleep(0.5)
    print(log()[-3000:])
    raise TimeoutError(what)


async def wait_up(min_boots, timeout=60):
    await wait_for(lambda: len(boots()) >= min_boots, timeout, "boot")
    return await wait_for(lambda: rpc("Shelly.GetInfoExt", timeout=5), timeout, "RPC")


def update(name):
    t = time.time()
    with open(name, "rb") as f:
        r = requests.post(f"{URL}/update", files={"file": f}, timeout=300)
    print(f"update: {r.status_code} {r.text.strip()} in {time.time() - t:.1f} s")
    return r.status_code == 200


def sha256_only(name):
    """Makes a copy with SHA256 checksums only, like stock firmware from Shelly."""
    res = LOG + ".sha256.zip"
    with zipfile.ZipFile(name) as src, zipfile.ZipFile(res, "w") as dst:
        files = {i.filename.split("/")[-1]: src.read(i) for i in src.infolist()}
        for i in src.infolist():
            data = src.read(i)
            if i.filename.endswith("manifest.json"):
                m = json.loads(data)
                for p in m["parts"].values():
                    p.pop("cs_sha1", None)
                    if "src" in p:
                        p["cs_sha256"] = hashlib.sha256(files[p["src"]]).hexdigest()
                data = json.dumps(m).encode()
            dst.writestr(i, data)
    return res


def start_stock_server(name):
    """Like updates.shelly.cloud and fwcdn.shelly.cloud."""
    tmp = os.path.dirname(LOG)

    class Handler(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            if self.headers["Host"] == "updates.shelly.cloud" and self.path.startswith("/update/"):
                url = "https://fwcdn.shelly.cloud/gen2/fw"
                data = json.dumps({"stable": {"version": "1.7.6", "build_id": "x", "url": url}, "time": 1})
                data = data.encode()
            elif self.headers["Host"] == "fwcdn.shelly.cloud" and self.path == "/gen2/fw":
                with open(name, "rb") as f:
                    data = f.read()
            else:
                self.send_error(404)
                return
            self.send_response(200)
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)

    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.load_cert_chain(f"{tmp}/srv.pem", f"{tmp}/srv.key")
    srv = http.server.ThreadingHTTPServer(("10.77.0.1", 443), Handler)
    srv.socket = ctx.wrap_socket(srv.socket, server_side=True)
    threading.Thread(target=srv.serve_forever, daemon=True).start()


async def install_stock():
    """Returns the last status before reboot."""
    rpc("Shelly.InstallStockFW")
    st = {}
    for _ in range(1200):
        await asyncio.sleep(0.25)
        try:
            new = rpc("Shelly.GetStockFWStatus", timeout=10)
        except requests.RequestException:
            break
        if new["state"] == "idle":  # Has already rebooted.
            break
        st = new
        if st["state"] in ("done", "error"):
            break
    return st


async def main():
    info = await wait_up(1)
    n0 = len(boots())
    slot = boots()[-1]
    comp = info["components"][0]
    cfg = {"name": "Test 1", "valve_type": -1}
    if comp["type"] == 3:  # Stateless switch
        cfg["in_mode"] = comp["in_mode"]
    rpc("Shelly.SetConfig", {"id": comp["id"], "type": comp["type"], "config": cfg})
    rpc("HAP.Setup", {"code": CODE, "id": "ABCD"})
    await asyncio.sleep(2)

    azc = AsyncZeroconf(interfaces=["10.77.0.1"])
    browser = AsyncServiceBrowser(
        azc.zeroconf, ["_hap._tcp.local.", "_hap._udp.local."], handlers=[lambda **kw: None]
    )
    ctl = Controller(async_zeroconf_instance=azc)
    await ctl.async_start()
    dev = None
    for _ in range(40):
        async for d in ctl.async_discover():
            if info["device_id"] in d.description.name or "Shelly" in d.description.name:
                dev = d
        if dev:
            break
        await asyncio.sleep(0.5)
    check("mDNS discovery", dev is not None)
    t = time.time()
    p = await (await dev.async_start_pairing("x"))(CODE)
    check("pairing", True)
    print(f"paired in {time.time() - t:.1f} s")
    accs = await p.list_accessories_and_characteristics()
    ons = [
        (a["aid"], ch["iid"])
        for a in accs
        for s in a["services"]
        for ch in s["characteristics"]
        if ch["type"].upper() == ON
    ]
    num_sw = sum(c["type"] == 0 for c in info["components"])
    check(f"{num_sw} switches", len(ons) >= num_sw, ons)
    if not ons:  # Device without outputs: name of the accessory.
        chars = [(a["aid"], ch) for a in accs for s in a["services"] for ch in s["characteristics"]]
        ons = [next((aid, ch["iid"]) for aid, ch in chars if ch["type"].upper().startswith("00000023"))]
    for i, ch in enumerate(ons[:num_sw]):
        # State cannot be read back, emulator does not implement that.
        await p.put_characteristics([(*ch, True)])
        await asyncio.sleep(1)
        check(f"switch {i + 1} on", f"Output {i + 1}: off -> on (HAP)" in log())
        await p.put_characteristics([(*ch, False)])

    # Built-in certificate is that of Shelly, not of the test server.
    start_stock_server(sha256_only(FW))
    st = await install_stock()
    check("unknown certificate rejected", st.get("state") == "error" and "connect" in st["message"], st)

    # Update, twice: both slots, and boot state in both formats.
    # The second time the way it is done with stock firmware.
    for i in range(2):
        if i == 0:
            # As if there had been another version.
            ver = rpc("Config.Get")["shelly"]["fw_version"]
            check("version is remembered", ver == info["version"], ver)
            rpc("Config.Set", {"config": {"shelly": {"fw_version": "2.0.0"}}, "save": True})
            check("update 1 accepted", update(FW))
        else:
            with open(os.path.dirname(LOG) + "/ca.pem", "rb") as f:
                rpc("FS.Put", {"filename": "test_ca.pem", "data": base64.b64encode(f.read()).decode()})
            t = time.time()
            st = await install_stock()
            print(f"stock: {st} in {time.time() - t:.1f} s")
            check("update 2 downloaded", st["state"] in ("installing", "done"), st)
        pct = [float(x) for x in re.findall(r"([\d.]+)% total", log())]
        check("progress", pct and max(pct) <= 100 and max(pct) > 80, pct)
        info = await wait_up(n0 + 1)
        n0 = len(boots())
        check(f"update {i + 1} booted from the other slot", boots()[-1] != slot, boots())
        slot = boots()[-1]
        check("still paired", info["hap_paired"])
        # The second update does not change the version.
        check("previous version is known", info["fw_prev"] == "2.0.0", info)
        check("settings are kept", info["components"][0]["name"] == "Test 1", info)
        # The client waits longer and longer between attempts to connect.
        for attempt in range(10):
            try:
                v = await asyncio.wait_for(p.get_characteristics(ons), 30)
                break
            except (AccessoryDisconnectedError, asyncio.TimeoutError):
                if attempt == 9:
                    raise
        check("HomeKit works after update", len(v) == len(ons) and all("value" in x for x in v.values()), v)
        await wait_for(lambda: log().count("Committed slot") > i, 60, "commit")
        rpc("Sys.Reboot")
        await wait_up(n0 + 1)
        n0 = len(boots())
        check(f"update {i + 1} is permanent", boots()[-1] == slot, boots())

    with zipfile.ZipFile(FW) as z:
        is_c3 = b'"esp32c3"' in z.read(next(n for n in z.namelist() if n.endswith("manifest.json")))
    # Emulator of ESP32-C3 is started again for every reboot, its RTC memory is lost.
    if not is_c3:
        rpc("Shelly.SetConfig", {"config": {"debug_en": True}})
        try:
            requests.post(f"{URL}/rpc/Shelly.Abort", json={}, timeout=5)
        except requests.exceptions.RequestException:
            pass
        info = await wait_up(n0 + 1)
        n0 = len(boots())
        r = info["resets"]
        check("crash is counted", r["reason"] == "crash" and r["crash"] == 1 and r["report"], r)
        report = requests.get(f"{URL}/debug/crash", timeout=20).text
        with open(LOG + ".crash", "w") as f:
            f.write(report)
        elf = glob.glob("build_QEMU/objs/*.elf")[0]
        out = subprocess.run([sys.executable, "tools/decode-crash.py", f.name, elf], capture_output=True, text=True)
        print(out.stdout, out.stderr)
        check("function that crashed is in the report", "AbortHandler" in out.stdout and "Task: mgos" in report)
        check("report has version", info["fw_build"] in report, report)
        # Messages of the other tasks have to get into the log too.
        text = requests.get(f"{URL}/debug/log", timeout=20).text
        check("messages of ESP-IDF are in the log", "ip: 10.77.0.10" in text, text)
        rpc("Shelly.SetConfig", {"config": {"debug_en": False}})
        rpc("Sys.Reboot")
        info = await wait_up(n0 + 1)
        n0 = len(boots())
        r = info["resets"]
        check("normal restart is not counted", r["reason"] == "restart" and r["crash"] == 1 and r["report"], r)

    check("broken update accepted", update(BROKEN))
    info = await wait_up(n0 + 2, 90)
    check("reverted automatically", boots()[-1] == slot and boots()[-2] != slot, boots())
    check("still paired after revert", info["hap_paired"])
    check("reason of the revert is known", is_c3 or info["resets"]["crash"] == 2, info["resets"])

    if STOCK:
        pos = len(log())
        check("stock firmware accepted", update(STOCK))
        # It starts and imports our settings. It won't get further, there is no WiFi.
        with zipfile.ZipFile(STOCK) as z:
            name = json.loads(z.read(next(n for n in z.namelist() if n.endswith("manifest.json"))))["name"]
        await wait_for(lambda: re.search(name + r" \d+\.\d+\.\d+ ", log()[pos:]), 90, "stock firmware")
        await wait_for(lambda: "Copying /old/" in log()[pos:], 90, "import of settings")
        check("stock firmware started", True)
    await p.close()
    await browser.async_cancel()
    await azc.async_close()
    print("FAILED" if failed else "ALL OK")


asyncio.run(main())
sys.exit(1 if failed else 0)
