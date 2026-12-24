#!/usr/bin/env python3
"""Wants the place of the copies of flycast-pogue on this computer: taker.py SECONDS. It passes on what each says to it to the others, as
if it were its own, and goes on with that when one has left. It makes up nothing. Says how many greetings it had, of how many ports."""
import signal
import socket
import sys
import time

FIRST, PORTS, HELLO = 47740, 8, 1
signal.signal(signal.SIGTERM, lambda *_: globals().update(until=0))
until = time.monotonic() + float(sys.argv[1])
mine = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
mine.bind(("", FIRST + PORTS - 1))
mine.setblocking(False)
said, count = {}, 0  # by port: its greeting to all, and the one to this address that says something back
while time.monotonic() < until:
    try:
        while True:
            data, at = mine.recvfrom(4096)
            if at[1] not in range(FIRST, FIRST + PORTS - 1) or len(data) < 54 or data[5] != HELLO:
                continue
            count += 1
            to_one = data[32:40] != bytes(8)
            if not to_one or data[40:48] != bytes(8):
                said.setdefault(at[1], {})[to_one] = data
            for to in said:
                if to != at[1]:
                    mine.sendto(data, ("127.0.0.1", to))
    except OSError:
        pass
    for port, greetings in said.items():
        for to in said:
            for data in greetings.values() if to != port else ():
                try:
                    mine.sendto(data, ("127.0.0.1", to))
                except OSError:
                    pass
    time.sleep(0.02)
print(count, "greetings heard, of", len(said), "ports")
