#!/usr/bin/env python3
"""Minimal NTP server. Usage: ntp.py <address>"""
import socket
import struct
import sys
import time

s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.bind((sys.argv[1], 123))
while True:
    d, addr = s.recvfrom(200)
    t = time.time() + 2208988800
    ts = struct.pack(">II", int(t), int((t % 1) * 2**32))
    s.sendto(struct.pack(">BBbb", 0x24, 2, 6, -20) + bytes(8) + b"LOCL" + ts + d[40:48] + ts + ts, addr)
