#!/usr/bin/env python3
"""Tests the first part of HomeKit pairing (SRP) many times.

Usage: test_pairing.py <url> [HAP port] [number of attempts]

In one of four attempts the shared secret starts with a zero byte, in another
one the public key does. Both happen by chance once in 256 times, see srp_fix.py.
"""
import http.client
import sys
import time

import requests
import srp_fix  # noqa: F401
from aiohomekit.crypto.srp import GENERATOR_VALUE, HK_KEY_LENGTH, MODULUS_VALUE, SrpClient

URL = sys.argv[1].rstrip("/")
PORT = int(sys.argv[2]) if len(sys.argv) > 2 else 9000
NUM = int(sys.argv[3]) if len(sys.argv) > 3 else 20
HOST = URL.split("//")[1].split(":")[0]
CODE = "111-22-333"


class Client(SrpClient):
    def new_key(self):
        self.a = self.generate_private_key()
        self.A = pow(GENERATOR_VALUE, self.a, MODULUS_VALUE)
        self.A_b = self.A.to_bytes(HK_KEY_LENGTH, "big")


def encode(items):
    out = b""
    for t, v in items:
        while True:
            out += bytes([t, min(len(v), 255)]) + v[:255]
            v = v[255:]
            if not v:
                break
    return out


def decode(data):
    res, last = {}, None
    while data:
        t, n = data[0], data[1]
        res[t] = (res[t] if t == last else b"") + data[2 : 2 + n]
        last = t if n == 255 else None
        data = data[2 + n :]
    return res


def post(conn, items):
    conn.request("POST", "/pair-setup", encode(items), {"Content-Type": "application/pairing+tlv8"})
    return decode(conn.getresponse().read())


def attempt(zero_secret, zero_key):
    conn = http.client.HTTPConnection(HOST, PORT, timeout=60)
    m2 = post(conn, [(6, b"\1"), (0, b"\0")])
    assert m2[6] == b"\2" and 7 not in m2, m2
    c = Client("Pair-Setup", CODE)
    c.set_salt(bytearray(m2[2]))
    c.set_server_public_key(m2[3].rjust(HK_KEY_LENGTH, b"\0"))
    limit = 1 << (HK_KEY_LENGTH * 8 - 8)
    while (c.A < limit) != zero_key or (not zero_key and (c.get_shared_secret() < limit) != zero_secret):
        c.new_key()
    m4 = post(conn, [(6, b"\3"), (3, c.A_b), (4, c.get_proof_bytes())])
    conn.close()
    return 7 not in m4 and c.verify_servers_proof_bytes(m4[4])


info = requests.post(f"{URL}/rpc/Shelly.GetInfoExt", json={}, timeout=20).json()
assert not info["hap_paired"], "already paired"
requests.post(f"{URL}/rpc/HAP.Setup", json={"code": CODE, "id": "ABCD"}, timeout=20).raise_for_status()
time.sleep(3)
failed = 0
start = time.time()
for i in range(NUM):
    zero_secret, zero_key = i % 4 == 3, i % 4 == 1
    if not attempt(zero_secret, zero_key):
        failed += 1
        print(f"FAIL attempt {i}, starts with zero: secret {zero_secret}, key {zero_key}", flush=True)
print(f"{'FAIL' if failed else 'PASS'} {NUM - failed} of {NUM} pairings, {time.time() - start:.0f} s")
sys.exit(1 if failed else 0)
