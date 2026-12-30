#!/usr/bin/env python3
"""Test of input modes of switches, doorbell with lock and number of HomeKit connections.

Needs the simulated device ShellyU25 since it controls inputs via RPC.
Usage: test_inputs.py http://address[:port]
"""
import socket
import sys
import time

import requests

URL = sys.argv[1].rstrip("/")
HOST = URL.split("//")[1].split(":")[0]
IN1, OUT1 = 12, 34
ok = True


def rpc(method, args=None):
    r = requests.post(f"{URL}/rpc/{method}", json=args or {}, timeout=5)
    assert r.ok, (method, args, r.status_code, r.text)
    return r.json()


def check(name, cond, info=""):
    global ok
    ok &= bool(cond)
    print("PASS" if cond else "FAIL", name, "" if cond else info, flush=True)


def info():
    return rpc("Shelly.GetInfoExt")


def find(id, *types):
    return next((c for c in info()["components"] if c["id"] == id and c["type"] in types), None)


def config(c, **kw):
    # These are always sent by the web interface.
    base = {"name": c["name"]} if "svc_type" not in c else {
        "name": c["name"], "svc_type": c["svc_type"], "valve_type": c["valve_type"] if c["svc_type"] == 3 else -1}
    rpc("Shelly.SetConfig", {"id": c["id"], "type": c["type"], "config": base | kw})
    time.sleep(2)


def level(on):
    rpc("Shelly.Mock.GPIO", {"pin": IN1, "level": on})


def out():
    return rpc("Shelly.Mock.GPIO", {"pin": OUT1})["out"]


def press(seconds=0.1):
    level(True)
    time.sleep(seconds)
    level(False)


SW = (0, 1, 2)
sw = lambda: find(1, *SW)  # noqa: E731
level(False)
time.sleep(2)

config(sw(), in_mode=0)
press()
time.sleep(0.2)
check("momentary: toggles immediately", out())
press()
time.sleep(0.2)
check("momentary: off", not out())

# Changes in quick succession are not lost, whatever else is going on.
config(sw(), in_mode=1)
bad = 0
for i in range(150):
    level(i % 2 == 0)
    if i % 3 == 0:
        info()  # Reads inputs too.
    time.sleep(0.002 * (i % 17))
    level(i % 2 == 1)
    time.sleep(0.25)
    bad += out() != (i % 2 == 1)
check("toggle: output always follows input", bad == 0, bad)
level(False)
time.sleep(0.3)

for mode in (5, 6, 8, -1):
    try:
        config(sw(), in_mode=mode)
        check(f"input mode {mode} rejected", False)
    except AssertionError:
        check(f"input mode {mode} rejected", True)

config(sw(), in_mode=7, auto_off=True, auto_off_delay=2)
level(True)
time.sleep(1.2)
check("activation once: on", out())
level(False)
time.sleep(0.2)
level(True)
time.sleep(1.2)
check("activation once: timer is not restarted, input does not matter", not out())
level(False)
time.sleep(0.3)
config(sw(), in_mode=0, auto_off=False)

check("no separate input", find(1, 3) is None)
config(sw(), homekit_button=True)
check("HomeKit button", find(1, 3) is not None, info()["components"])
press()
time.sleep(0.25)
check("not toggled yet", not out())
time.sleep(0.6)
check("single press toggles", out())
check("single press event", find(1, 3)["last_ev"] == 0, find(1, 3))
press()
time.sleep(0.1)
press()
time.sleep(0.9)
check("double press does not", out() and find(1, 3)["last_ev"] == 1, find(1, 3))
press(1.3)
time.sleep(0.3)
check("long press does not", out() and find(1, 3)["last_ev"] == 2, find(1, 3))
config(sw(), homekit_button=False)
check("HomeKit button removed", find(1, 3) is None)

# Doorbell and lock
config(sw(), in_mode=3, svc_type=2)
config(find(1, 3), type=10, in_mode=0)
check("doorbell", find(1, 10) is not None and not sw()["lock_doorbell"], info()["components"])
config(sw(), lock_doorbell=True)
check("doorbell with lock", find(1, 10) is not None and sw()["lock_doorbell"], info()["components"])
press()
time.sleep(0.8)
check("doorbell rings", find(1, 10)["last_ev"] == 0, find(1, 10))

# Number of connections
rpc("HAP.Setup", {"code": "111-22-333", "id": "ABCD"})
time.sleep(1.5)
limit = info()["hap_ip_conns_limit"]
check("maximum by default", info()["hap_ip_conns_max"] == limit, info())
for n in (1, limit + 1, 0):
    try:
        rpc("Shelly.SetConfig", {"config": {"hap_max_sessions": n}})
        check(f"{n} connections rejected", False)
    except AssertionError:
        check(f"{n} connections rejected", True)
free = rpc("Sys.GetInfo").get("ram_free")
rpc("Shelly.SetConfig", {"config": {"hap_max_sessions": 2}})
rpc("Sys.Reboot")
time.sleep(5)
i = info()
check("2 connections", i["hap_ip_conns_max"] == 2, i)
check("settings survive a reboot", sw()["lock_doorbell"] and find(1, 10), i["components"])


def hap():
    s = socket.create_connection((HOST, 9000), timeout=40)
    s.sendall(b"GET /accessories HTTP/1.1\r\nHost: x\r\n\r\n")
    return s


conns = [hap() for _ in range(2)]
for c in conns:
    check("connection works", b"HTTP/1.1 " in c.recv(100))
check("both in use", info()["hap_ip_conns_active"] == 2, info())
t = time.time()
try:
    check("another one replaces the oldest", b"HTTP/1.1 " in hap().recv(100))
except TimeoutError:
    check("another one replaces the oldest", False, "timeout")
print(f"     after {time.time() - t:.1f} s")
check("still two", info()["hap_ip_conns_active"] <= 2, info())

print("ALL OK" if ok else "FAILED")
sys.exit(0 if ok else 1)
