#!/usr/bin/env python3
"""Tests Mongoose on top of LwIP of the ESP8266. See http.c for what the server does.

Usage: sudo test_http.py <program made by build.sh http>
"""
import asyncio
import http.server
import os
import random
import socket
import struct
import subprocess
import sys
import threading
import time

import requests
import websockets

IF = "shtap1"
HOST = "10.78.0.2"
URL = f"http://{HOST}"
BIG = bytes((i * 7 + i // 256) & 0xFF for i in range(100000))
os.environ["no_proxy"] = os.environ["NO_PROXY"] = HOST


class Server(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.send_header("Content-Length", "7000")
        self.end_headers()
        self.wfile.write(bytes(7000))

    def log_message(self, *args):
        pass


def get_big(session=requests):
    assert session.get(f"{URL}/big", timeout=15).content == BIG


def echo(session=requests):
    data = random.randbytes(random.randrange(1, 7000))
    assert session.post(f"{URL}/echo", data=data, timeout=15).content == data


def parallel(num, func):
    errors = []

    def run():
        try:
            func()
        except Exception as e:  # pylint: disable=broad-except
            errors.append(repr(e))

    threads = [threading.Thread(target=run) for _ in range(num)]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    assert not errors, errors


def keepalive():
    s = requests.Session()
    for _ in range(100):
        echo(s)


async def ws():
    async with websockets.connect(f"ws://{HOST}/ws", proxy=None) as w:
        for _ in range(100):
            data = random.randbytes(random.randrange(1, 6000))
            await w.send(data)
            assert await asyncio.wait_for(w.recv(), 60) == data


def fetch():
    """Outgoing connections."""
    r = requests.get(f"{URL}/fetch?http://10.78.0.1:8001/", timeout=15)
    assert r.text == "7000", r.text
    r = requests.get(f"{URL}/fetch?http://10.78.0.1:8002/", timeout=15)
    assert r.status_code == 502, r.text


def rude():
    """Connections that are reset or closed in the middle of things."""
    for i in range(60):
        s = socket.create_connection((HOST, 80), timeout=20)
        if i % 3:
            s.sendall([b"GET /big HTTP/1.1\r\n\r\n", b"POST /echo HTTP/1.1\r\nContent-Length: 5000\r\n\r\nabc"][i % 2])
        if i % 3 and i % 4 == 2:
            s.recv(1000)
        if i % 2:
            s.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
        s.close()


def slow():
    """Client that does not read for a while."""
    s = socket.create_connection((HOST, 80), timeout=15)
    s.sendall(b"GET /big HTTP/1.1\r\nConnection: close\r\n\r\n")
    time.sleep(3)
    data = b""
    while not data.endswith(BIG):
        d = s.recv(1000)
        assert d, len(data)
        data += d
    s.close()


def ip(*args):
    subprocess.check_call(["ip", *args])


def run(loss):
    env = dict(os.environ, LOSS=str(loss))
    p = subprocess.Popen([sys.argv[1], IF], env=env)
    try:
        time.sleep(1)
        tests = {
            "big": get_big,
            "echo": echo,
            "keepalive": keepalive,
            "4 at once": lambda: parallel(4, get_big),
            "websocket": lambda: asyncio.run(ws()),
            "fetch": fetch,
            "rude": rude,
            "slow": slow,
            "alive": lambda: parallel(4, echo),
        }
        for name, func in tests.items():
            t = time.time()
            func()
            print(f"PASS {name}, {time.time() - t:.1f} s", flush=True)
        requests.get(f"{URL}/quit", timeout=15)
        assert p.wait(60) == 0, "errors or leaks at exit"
        print("PASS exit", flush=True)
    finally:
        p.kill()


ip("tuntap", "add", IF, "mode", "tap")
try:
    ip("addr", "add", "10.78.0.1/24", "dev", IF)
    ip("link", "set", IF, "up")
    threading.Thread(target=http.server.ThreadingHTTPServer(("10.78.0.1", 8001), Server).serve_forever, daemon=True).start()
    for l in (0, 50):
        print(f"--- {'1/' + str(l) if l else 'no'} packets lost")
        run(l)
finally:
    ip("link", "del", IF)
print("ALL OK")
