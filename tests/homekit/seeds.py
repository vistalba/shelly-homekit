#!/usr/bin/env python3
"""Writes inputs that the fuzzer starts with, see step() in fuzz.c. Usage: seeds.py <directory>"""
import os, sys

out = sys.argv[1]
os.makedirs(out, exist_ok=True)
U = "pair-setup pair-verify pairings identify accessories PUT-characteristics prepare secure-message read resource characteristics".split()
TLV, JSON, BIN, NO = range(4)
tlv = lambda *a: b"".join(bytes([t, len(v[i : i + 255])]) + v[i : i + 255] for t, v in a for i in range(0, max(len(v), 1), 255))
op = lambda n, c=0: bytes([n | c << 4])
size = lambda d: bytes([len(d) & 255, len(d) >> 8])
req = lambda uri, typ, body=b"", c=0: op(11, c) + bytes([U.index(uri) | typ << 4]) + size(body) + body
get = lambda q, c=0: op(10, c) + b"\0" + size(q) + q
login = lambda key=0, c=0: op(0, c) + op(2, c) + bytes([key])
wait = lambda ms: op(3) + bytes([ms])
sec = lambda s: op(4) + bytes([s])
event = lambda n: op(5) + bytes([n])
raw = lambda d, c=0: op(9, c) + size(d) + d

m1 = tlv((6, b"\1"), (0, b"\0"))
m3 = tlv((6, b"\3"), (3, b"\x22" * 384), (4, b"\x11" * 64))
ident = b"11111111-2222-3333-4444-555555555555"
m5 = tlv((6, b"\5"), (5, tlv((1, ident), (3, b"\x33" * 32), (10, b"\x44" * 64)) + bytes(16)))
setup = op(0) + req("pair-setup", TLV, m1) + req("pair-setup", TLV, m3) + wait(200) * 7 + req("pair-setup", TLV, m5)
v1 = tlv((6, b"\1"), (3, b"\x55" * 32))
v3 = tlv((6, b"\3"), (5, tlv((1, b"AB\0"), (10, b"\x44" * 64)) + bytes(16)))
w = lambda s: b'{"characteristics":[' + s + b"]}"
c = lambda iid, s: b'{"aid":2,"iid":%d,%s}' % (iid, s)

seeds = {
    "setup": b"\0" + setup,
    "setup_verify": b"\0" + setup + op(1) + op(0) + req("pair-verify", TLV, v1),
    "setup_flags": b"\0" + op(0) + req("pair-setup", TLV, m1 + tlv((19, b"\x10\0\0\1"))),
    "setup_two": b"\0" + op(0) + op(0, 1) + req("pair-setup", TLV, m1) + req("pair-setup", TLV, m3) + req("pair-verify", TLV, v1, 1) + wait(200) * 7,
    "verify": b"\1" + op(0) + req("pair-verify", TLV, v1) + req("pair-verify", TLV, v3) + req("accessories", NO),
    "resume": b"\1" + op(0) + req("pair-verify", TLV, v1 + tlv((0, b"\6"), (14, b"\1" * 8), (5, b"\0" * 16))),
    "pairings_list": b"\3" + login() + req("pairings", TLV, tlv((6, b"\1"), (0, b"\5"))),
    "pairings_add": b"\1" + login() + req("pairings", TLV, tlv((6, b"\1"), (0, b"\3"), (1, ident), (3, b"\3" * 32), (11, b"\0"))),
    "pairings_remove": b"\3" + login() + login(1, 1) + req("pairings", TLV, tlv((6, b"\1"), (0, b"\4"), (1, b"AB\0"))) + req("accessories", NO, c=1),
    "accessories": b"\1" + login() + req("accessories", NO) + req("read", NO) + req("identify", NO),
    "identify": b"\0" + op(0) + req("identify", NO),
    "get": b"\1" + login() + get(b"id=2.49,2.50,2.51,2.52,2.53,2.54,2.55,2.56,2.57,2.58,1.2,9.9&meta=1&perms=1&type=1&ev=1") + get(b"id=2.49"),
    "write": b"\1" + login() + req("PUT-characteristics", JSON, w(b",".join([
        c(49, b'"value":true,"ev":true'), c(51, b'"value":200'), c(52, b'"value":12,"r":true'), c(53, b'"value":18446744073709551615'),
        c(54, b'"value":-5,"remote":true'), c(55, b'"value":12.5e0'), c(56, b'"value":"a\\u00e4\\n"'), c(57, b'"value":"AAECAw=="'),
        c(58, b'"value":"AQEAAgID/w=="')]))),
    "limits": b"\1" + login() + b"".join(req("PUT-characteristics", JSON, w(c(i, b'"value":%d' % v))) + req("accessories", NO)
        for i, v in ((52, 3001), (54, -5), (53, 60001), (55, 200))),
    "timed": b"\1" + login() + req("prepare", JSON, b'{"ttl":2500,"pid":11122333}') + req("PUT-characteristics", JSON, b'{"pid":11122333,"characteristics":[{"aid":2,"iid":50,"value":1,"authData":"AAAA"}]}'),
    "events": b"\1" + login() + req("PUT-characteristics", JSON, w(b",".join(c(i, b'"ev":true') for i in range(49, 59)))) + b"".join(event(i) for i in range(10)) + sec(2)
        + op(8) + b"\0\0" + req("PUT-characteristics", JSON, w(c(49, b'"ev":false'))) + op(1),
    "token": b"\1" + login() + req("secure-message", BIN, b"\0\x10\1\0\0") + req("secure-message", BIN, b"\0\x12\1\0\0"),
    "memory": b"\1" + login() + op(6) + b"\xe3" + req("accessories", NO) + req("read", NO),
    "raw": b"\0" + op(0) + raw(b"POST /pair-setup HTTP/1.1\r\nContent-Length: 6\r\nContent-Type: application/pairing+tlv8\r\n\r\n") + raw(m1) + raw(b"GET /accessories HTTP/1.1\r\n\r\nGET / HTTP/1.1\r\n\r\n"),
    "frame": b"\1" + login() + raw(b"\x05\0GET /" + bytes(16)) + raw(b"\xff\xff") ,
    "stop": b"\0" + op(0) + req("pair-setup", TLV, m1) + req("pair-setup", TLV, m3),
}
for name, data in seeds.items():
    with open(os.path.join(out, name), "wb") as f:
        f.write(data)
