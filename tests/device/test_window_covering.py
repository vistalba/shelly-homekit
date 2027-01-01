#!/usr/bin/env python3
"""Test of roller shutter mode, with and without slats, on a simulated motor.

Needs the simulated device ShellyU25: relays are read and power consumption is set via RPC.
Usage: test_window_covering.py http://address[:port]
"""
import asyncio
import sys
import threading
import time

import requests
import srp_fix  # noqa: F401
from aiohomekit import Controller
from zeroconf.asyncio import AsyncServiceBrowser, AsyncZeroconf

URL = sys.argv[1].rstrip("/")
OUT_OPEN, OUT_CLOSE, IN_OPEN, IN_CLOSE = 34, 35, 12, 13
TRAVEL_S, SLAT_S = 8, 0.8
UUID = "%08X-0000-1000-8000-0026BB765291"
CUR_POS, TGT_POS, CUR_TILT, TGT_TILT, HOLD = (UUID % x for x in (0x6D, 0x7C, 0x6C, 0x7B, 0x6F))
ok = True


def rpc(method, args=None, session=requests):
    r = session.post(f"{URL}/rpc/{method}", json=args or {}, timeout=5)
    assert r.ok, (method, args, r.status_code, r.text)
    return r.json()


def check(name, cond, info=""):
    global ok
    ok &= bool(cond)
    print("PASS" if cond else "FAIL", name, "" if cond else info, flush=True)


class Motor(threading.Thread):
    """A venetian blind: when it starts to move, slats turn first."""

    def __init__(self):
        super().__init__(daemon=True)
        self.pos, self.slat, self.power = 60.0, 0.0, 100
        self.both, self.reversals, self.on = False, [], []

    def run(self):
        s, last, prev_dir, w, stopped = requests.Session(), time.time(), 0, [0, 0], 0
        while True:
            try:
                up = rpc("Shelly.Mock.GPIO", {"pin": OUT_OPEN}, s)["out"]
                down = rpc("Shelly.Mock.GPIO", {"pin": OUT_CLOSE}, s)["out"]
            except (AssertionError, requests.RequestException):
                up = down = False  # Rebooting
                w = [0, 0]
                time.sleep(0.2)
            now = time.time()
            dt, last = now - last, now
            self.both |= up and down
            d = up - down
            if d != prev_dir:
                if d and prev_dir:
                    self.reversals.append(0)
                elif d:
                    self.on.append([d, now, None])
                    self.reversals.append(now - stopped)
                else:
                    stopped = now
                    self.on[-1][2] = now
            # Time passed belongs to the previous state.
            left, end = dt, 100 if prev_dir > 0 else 0
            if prev_dir:
                need = abs(end - self.slat) / 100 * SLAT_S
                t = min(need, left)
                self.slat += prev_dir * t / SLAT_S * 100
                left -= t
                if left > 0:
                    self.slat = end
                    self.pos = min(100, max(0, self.pos + prev_dir * left / TRAVEL_S * 100))
            prev_dir = d
            moving = d and not (self.pos == end and self.slat == end)
            want = [self.power if moving and d > 0 else 0, self.power if moving and d < 0 else 0]
            for i in range(2):
                if want[i] != w[i]:
                    rpc("Shelly.Mock.SetPM", {"id": i + 1, "w": want[i]}, s)
            w = want
            time.sleep(0.004)


motor = Motor()


def wc():
    return rpc("Shelly.GetInfoExt")["components"][0]


def config(**kw):
    c = wc()
    rpc("Shelly.SetConfig", {"id": c["id"], "type": c["type"], "config": kw})
    time.sleep(2.5)


def state(**kw):
    c = wc()
    rpc("Shelly.SetState", {"id": c["id"], "type": c["type"], "state": kw})


def settle(timeout=40):
    """Wait until nothing has happened for a while."""
    quiet = time.time()
    end = quiet + timeout
    while time.time() < end:
        if wc()["state"] != 0:
            quiet = time.time()
        if time.time() - quiet > 0.8:
            return wc()
        time.sleep(0.05)
    raise Exception(f"Still moving: {wc()}")


def check_at(name, pos, slat=None, tol=3, slat_tol=6):
    c = settle()
    good = abs(motor.pos - pos) <= tol and abs(c["cur_pos"] - pos) <= tol and c["cur_pos"] == c["tgt_pos"]
    if slat is not None:
        good &= abs(motor.slat - slat) <= slat_tol and abs(c["cur_slat"] - slat) <= 1
        good &= c["cur_slat"] == c["tgt_slat"]
    check(name, good, f"motor {motor.pos:.1f} {motor.slat:.1f}, {c}")
    return c


def press(pin, seconds):
    rpc("Shelly.Mock.GPIO", {"pin": pin, "level": True})
    time.sleep(seconds)
    rpc("Shelly.Mock.GPIO", {"pin": pin, "level": False})


def test_rpc():
    rpc("Shelly.SetConfig", {"id": -1, "type": -1, "config": {"sys_mode": 1}})
    time.sleep(2.5)
    for pin in (IN_OPEN, IN_CLOSE):
        rpc("Shelly.Mock.GPIO", {"pin": pin, "level": False})
    c = wc()
    check("slats are off by default", not c["slat_en"] and not c["man_cal"] and not c["cal_done"], c)
    motor.start()
    state(state=10)
    c = check_at("calibration", 50)
    check("movement time", abs(c["move_time_ms"] / 1000 - TRAVEL_S - SLAT_S) < 0.8, c)
    state(tgt_pos=0)
    c = check_at("closed", 0)
    state(tgt_pos=100)
    time.sleep(1.5)
    check("power is reported", wc()["apower"] == 100, wc())
    check_at("open", 100)
    press(IN_CLOSE, 0.2)
    time.sleep(3)
    press(IN_CLOSE, 0.2)
    c = settle()
    check("stopped by a button", 40 < c["cur_pos"] < 90 and abs(c["cur_pos"] - motor.pos) < 6, (c, motor.pos))
    state(tgt_pos=0)
    settle()
    try:
        state(tgt_slat=50)
        check("no slats without slat control", False)
    except AssertionError:
        check("no slats without slat control", True)

    # Settings are checked and unrelated ones are kept.
    for bad in ({"slat_open_time_ms": 100}, {"slat_close_time_ms": 60000}, {"slat_step": 0}, {"man_cal": True, "move_time_ms": 10}):
        try:
            config(**bad)
            check(f"rejected {bad}", False)
        except AssertionError:
            check(f"rejected {bad}", True)

    motor.reversals.clear()
    config(slat_en=True, slat_open_time_ms=int(SLAT_S * 1000), slat_close_time_ms=int(SLAT_S * 1000), slat_step=20)
    c = wc()
    check("slat settings", c["slat_en"] and c["slat_open_time_ms"] == 800 and c["cal_done"] and c["cur_slat"] == 0, c)
    state(tgt_slat=40)
    check_at("slats 40% while closed", 0, 40)
    state(tgt_slat=60)
    check_at("slats 60%", 0, 60)
    state(tgt_pos=0)
    check_at("closing again closes slats", 0, 0)
    state(tgt_pos=50)
    check_at("moved up, slats are open", 50, 100)
    state(tgt_slat=30)
    check_at("slats 30%", 50, 30)
    state(tgt_pos=20, tgt_slat=50)
    check_at("position and slats at once", 20, 50)
    state(tgt_pos=100)
    check_at("fully open", 100, 100)
    n = len(motor.on)
    state(tgt_slat=30)
    time.sleep(2.5)
    check_at("slats cannot be turned if fully open", 100, 100)
    check("motor was off", len(motor.on) == n)
    state(tgt_slat=50)
    time.sleep(0.5)
    state(tgt_pos=0)
    check_at("slats first, then position", 0, 50)
    state(tgt_pos=40)
    time.sleep(1.8)
    state(tgt_pos=-1)
    c = settle()
    check("stop", 5 < c["cur_pos"] < 30 and abs(c["cur_pos"] - motor.pos) < 4, (c, motor.pos))

    # Buttons
    state(tgt_pos=50)
    check_at("moved up", 50, 100)
    press(IN_CLOSE, 0.2)
    check_at("short press: one step", 50, 80)
    press(IN_CLOSE, 0.2)
    check_at("another step", 50, 60)
    press(IN_OPEN, 0.2)
    check_at("a step back", 50, 80)
    press(IN_CLOSE, 1.3)
    time.sleep(1)
    check("long press moves the cover", wc()["tgt_pos"] == 0, wc())
    press(IN_OPEN, 0.2)
    c = settle()
    check("short press stops it", 10 < c["cur_pos"] < 48 and abs(c["cur_pos"] - motor.pos) < 4, (c, motor.pos))
    press(IN_OPEN, 1.3)
    check_at("long press", 100, 100)

    # Position of slats is retained
    config(slat_retain=True)
    state(tgt_pos=50, tgt_slat=40)
    check_at("position and slats", 50, 40)
    state(tgt_pos=30)
    check_at("slats are retained", 30, 40)
    state(tgt_pos=60)
    time.sleep(1)
    state(tgt_pos=0)
    check_at("not if closed", 0, 0)
    config(slat_retain=False, slat_precise=True)
    motor.slat = 25
    state(tgt_slat=50)
    settle()
    state(tgt_slat=70)
    check_at("precise: error is gone", 0, 70)
    c = rpc("Shelly.GetInfoExt")
    check("no reversing without a pause", not motor.both and min(motor.reversals) > 0.4, motor.reversals)

    # Manual calibration, consumption is too low to be useful
    motor.power = 2
    config(slat_precise=False, man_cal=True, move_time_ms=int((TRAVEL_S + SLAT_S) * 1000))
    state(tgt_pos=0)
    check_at("manual calibration: closed", 0, 0)
    state(tgt_pos=50, tgt_slat=50)
    check_at("manual calibration: position and slats", 50, 50)
    state(tgt_pos=100)
    check_at("manual calibration: open", 100, 100)
    motor.power = 100
    state(tgt_pos=0)
    check_at("closed", 0, 0)
    c = wc()
    rpc("Sys.Reboot")
    time.sleep(4)
    keys = [k for k in c if k.startswith("slat_") or k in ("man_cal", "move_time_ms", "cur_pos", "cur_slat")]
    check("settings survive a reboot", [c[k] for k in keys] == [wc()[k] for k in keys], (c, wc()))


async def test_homekit():
    rpc("HAP.Setup", {"code": "111-22-333", "id": "ABCD"})
    zc = AsyncZeroconf()
    browser = AsyncServiceBrowser(zc.zeroconf, ["_hap._tcp.local.", "_hap._udp.local."], handlers=[lambda **_: None])
    controller = Controller(async_zeroconf_instance=zc)
    await controller.async_start()
    device = None
    for _ in range(30):
        async for d in controller.async_discover():
            if "Shelly" in d.description.name:
                device = d
        if device:
            break
        await asyncio.sleep(0.5)
    pairing = await (await device.async_start_pairing("x"))("111-22-333")
    ids, chars = {}, {}
    for a in await pairing.list_accessories_and_characteristics():
        for s in a["services"]:
            for ch in s["characteristics"]:
                ids[ch["type"].upper()] = (a["aid"], ch["iid"])
                chars[ch["type"].upper()] = ch
    t = chars.get(TGT_TILT, {})
    check("tilt in HomeKit", (t.get("minValue"), t.get("maxValue"), t.get("format")) == (-90, 0, "int"), t)
    events = []
    pairing.dispatcher_connect(lambda d: events.append({k: v.get("value") for k, v in d.items()}))
    await pairing.subscribe([ids[x] for x in (CUR_POS, TGT_POS, CUR_TILT, TGT_TILT)])

    async def wait(name, pos, slat):
        await asyncio.to_thread(check_at, name, pos, slat)
        await asyncio.sleep(1.5)
        r = await pairing.get_characteristics([ids[x] for x in (CUR_POS, TGT_POS, CUR_TILT, TGT_TILT)])
        v = [r[ids[x]]["value"] for x in (CUR_POS, TGT_POS, CUR_TILT, TGT_TILT)]
        angle = slat * 0.9 - 90
        check(f"{name}: values", abs(v[0] - pos) <= 3 and v[0] == v[1] and abs(v[2] - angle) <= 1 and v[2] == v[3], v)

    put = lambda *kv: pairing.put_characteristics([(*ids[k], v) for k, v in kv])  # noqa: E731
    await put((TGT_POS, 40), (TGT_TILT, -45))
    await wait("scene", 40, 50)
    await put((TGT_TILT, 0))
    await wait("horizontal", 40, 100)
    await put((TGT_TILT, -90))
    await wait("vertical", 40, 0)
    check("events", any(ids[CUR_TILT] in e for e in events) and any(ids[CUR_POS] in e for e in events), events)
    await put((TGT_POS, 0))
    await asyncio.sleep(1)
    await put((HOLD, True))
    c = await asyncio.to_thread(settle)
    check("hold", 5 < c["cur_pos"] < 40 and abs(c["cur_pos"] - motor.pos) < 4, (c, motor.pos))

    # Commands right after each other: slider does what it says, taps on the tile (always 0 if the
    # cover is not closed or closing) cycle through open - stop - close - stop.
    await asyncio.to_thread(config, slat_en=False)
    # Server uses another port after this change until it is restarted.
    rpc("Sys.Reboot")
    await asyncio.sleep(5)

    async def go(name, pos, want):
        await put((TGT_POS, pos))
        c = await asyncio.to_thread(settle)
        check(name, abs(c["cur_pos"] - want) < 3 and abs(motor.pos - want) < 4, (c, motor.pos))

    async def stop(name, first, second):
        await put((TGT_POS, first))
        await asyncio.sleep(3)
        await put((TGT_POS, second))
        c = await asyncio.to_thread(settle)
        check(name, 15 < c["cur_pos"] < 85 and abs(c["cur_pos"] - motor.pos) < 6, (c, motor.pos))

    await go("slider: open", 100, 100)
    await go("slider: half closed", 50, 50)
    await go("slider: open after half closed", 100, 100)
    await go("slider: half closed again", 50, 50)
    await go("slider: closed after half closed", 0, 0)
    await go("slider: half open", 50, 50)
    await go("slider: closed after half open", 0, 0)
    await go("slider: half open again", 50, 50)
    await go("slider: open after half open", 100, 100)
    await go("closed", 0, 0)
    await stop("tap while opening: stop", 100, 0)
    await go("next tap: close", 0, 0)
    await go("open", 100, 100)
    await stop("tap while closing: stop", 0, 100)
    await go("next tap: open", 0, 100)
    await stop("stopped again", 0, 100)
    await go("slider: open after a stop", 100, 100)
    await pairing.close()
    await controller.async_stop()
    await browser.async_cancel()
    await zc.async_close()


test_rpc()
asyncio.run(test_homekit())
print("ALL OK" if ok else "FAILED")
sys.exit(0 if ok else 1)
