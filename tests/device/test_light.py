#!/usr/bin/env python3
"""Test of lights: all modes of RGBW2.

Needs the simulated device ShellyURGBW2.
Usage: test_light.py http://address[:port]
"""
import sys
import time

import requests

URL = sys.argv[1].rstrip("/")
LIGHT = 11
MODES = {3: ("RGB", 1), 4: ("RGBW", 1), 5: ("RGB+W", 2), 6: ("CCT", 2), 7: ("white", 4)}
ok = True


def call(method, args=None):
    return requests.post(f"{URL}/rpc/{method}", json=args or {}, timeout=5)


def rpc(method, args=None):
    r = call(method, args)
    assert r.ok, (method, args, r.status_code, r.text)
    return r.json()


def check(name, cond, info=""):
    global ok
    ok &= bool(cond)
    print("PASS" if cond else "FAIL", name, "" if cond else info, flush=True)


def info():
    return rpc("Shelly.GetInfoExt")


def wait_mode(mode):
    for _ in range(60):
        try:
            i = info()
            if i["sys_mode"] == mode:
                return i
        except (AssertionError, KeyError, requests.RequestException):
            pass
        time.sleep(0.25)
    raise Exception(f"Mode {mode} not active: {i}")


def lights():
    return [c for c in info()["components"] if c["type"] == LIGHT]


for mode, (name, num) in MODES.items():
    if info()["sys_mode"] != mode:
        rpc("Shelly.SetConfig", {"id": -1, "type": -1, "config": {"sys_mode": mode}})
        time.sleep(1.5)
        wait_mode(mode)
    ls = lights()
    check(f"{name}: {num} lights", len(ls) == num, ls)
    for c in ls:
        ref = {"id": c["id"], "type": c["type"]}
        rpc("Shelly.SetConfig", {**ref, "config": {"transition_time": 100, "auto_off": False}})
        want = {"state": True, "brightness": 40 + c["id"], "hue": 200, "saturation": 70, "color_temperature": 300}
        rpc("Shelly.SetState", {**ref, "state": want})
        time.sleep(0.3)
        now = lights()[c["id"] - 1]
        check(f"{name}: light {c['id']} on", {k: now[k] for k in want} == want, now)
        check(f"{name}: light {c['id']} keeps its name", now["name"] == c["name"], now)
        for bad in ({"brightness": 101}, {"hue": 361}, {"saturation": 101}, {"color_temperature": 49}):
            check(f"{name}: {bad} rejected", not call("Shelly.SetState", {**ref, "state": bad}).ok)
        for hue in range(0, 361, 60):
            rpc("Shelly.SetState", {**ref, "state": {"hue": hue}})
        rpc("Shelly.SetState", {**ref, "state": {"toggle": True}})
        check(f"{name}: light {c['id']} off", not lights()[c["id"] - 1]["state"])

ref = {"id": 1, "type": LIGHT}
rpc("Shelly.SetConfig", {**ref, "config": {"auto_off": True, "auto_off_delay": 0.5}})
rpc("Shelly.SetState", {**ref, "state": {"state": True}})
check("on", lights()[0]["state"])
time.sleep(1.2)
check("turned off automatically", not lights()[0]["state"])
print("ALL OK" if ok else "FAILED")
sys.exit(0 if ok else 1)
