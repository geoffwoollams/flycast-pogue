#!/usr/bin/env python3
"""Sends the copies of flycast-pogue on this computer what they shouldn't trust: stranger.py SECONDS. Noise; what they send, cut
short, lengthened, with bytes changed, or as it was but from elsewhere; so many consoles that aren't there that no place is left, and
then one's greeting as if it were its own; and a few consoles that greet as they should and then send what no console does."""
import random
import signal
import socket
import sys
import time

FIRST, PORTS = 47740, 8
random.seed(1)
signal.signal(signal.SIGTERM, lambda *_: globals().update(until=0))
until = time.monotonic() + float(sys.argv[1])
mine = None
for port in range(FIRST + PORTS - 1, FIRST - 1, -1):  # where greetings go to
    try:
        mine = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        mine.bind(("", port))
        break
    except OSError:
        mine = None
mine.setblocking(False)


class Console:
    """Greets, says back what it was told, and so is believed"""

    def __init__(self, number):
        self.socket = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.socket.bind(("127.0.0.1", 0))
        self.socket.setblocking(False)
        self.id = random.randbytes(7) + b"\x01"
        self.mac = bytes((2, 1, 1, 1, 1, number))
        self.words, self.number, self.believed = {}, 0, False

    def message(self, kind):
        return heard[0][:5] + bytes((kind,)) + self.id

    def listen(self):
        try:
            while True:
                data, at = self.socket.recvfrom(4096)
                if len(data) == 54 and data[5] == 1:
                    self.words[at[1]] = data[32:40]
                elif len(data) > 18 and data[5] == 3:  # only who is believed gets any
                    self.believed = True
                    frames.append(data[18:])
                    del frames[:-50]
                    heard.append(data)
                    del heard[:-50]
        except OSError:
            pass

    def greet(self, to):
        ip = 0x0A2F0200 + self.mac[5]
        self.send(self.message(1) + heard[0][14:22] + self.mac + ip.to_bytes(4, "little") + bytes(range(8)) + self.words.get(to, bytes(8))
                  + socket.inet_aton("127.0.0.1") + to.to_bytes(2, "big"), to)

    def disturb(self, to):
        self.number = (self.number + random.choice((1, 1, 1, 0, 40, 5000))) % 65536
        if frames and random.randrange(3):
            frame = bytearray(random.choice(frames))
            frame[6:12] = self.mac
            for _ in range(random.randrange(8)):
                frame[random.randrange(len(frame))] = random.randrange(256)
        else:
            frame = bytearray(b"\xff" * 6 + self.mac + random.randbytes(random.randrange(1600)))
        if len(frame) > 42:
            frame[42] = 0  # not the test disc's own kind, which it believes from any console in its network
        parts = random.choice((b"\0\1", b"\0\1", b"\0\2", b"\1\2", random.randbytes(2)))
        self.send(self.message(3) + self.number.to_bytes(2, "little") + parts + frame, to)

    def send(self, data, to):
        try:
            self.socket.sendto(data, ("127.0.0.1", to))
        except OSError:
            pass


heard, frames, greetings, sent, turn = [], [], {}, 0, 0
consoles = [Console(number) for number in range(3)]
while time.monotonic() < until:
    try:
        while True:
            data, at = mine.recvfrom(4096)
            if at[1] in range(FIRST, FIRST + PORTS - 1) and len(data) >= 32:
                if data[5] == 1:
                    greetings[at[1]] = data
                heard = (heard + [data])[-50:]
    except OSError:
        pass
    turn += 1
    for console in consoles:
        console.listen()
        for to in range(FIRST, FIRST + PORTS - 1) if heard else ():
            if turn % 50 == 0:
                console.greet(to)
            elif turn % 5 == 0:
                console.disturb(to)
    if turn % 25 == 0:
        for to in greetings:
            for other, greeting in greetings.items():
                if other != to:
                    for _ in range(40):
                        mine.sendto(greeting[:6] + random.randbytes(8) + greeting[14:], ("127.0.0.1", to))
                    mine.sendto(greeting, ("127.0.0.1", to))
    for to in range(FIRST, FIRST + PORTS - 1):
        kind = random.randrange(6)
        if kind == 0 or not heard:
            data = random.randbytes(random.randrange(1500))
        else:
            data = bytearray(random.choice(heard))
            if kind == 1:
                data = data[:random.randrange(len(data) + 1)]
            elif kind == 2:
                data += random.randbytes(random.randrange(1200))
            elif kind == 3:  # another console
                data[6:14] = random.randbytes(8)
                for _ in range(random.randrange(4)):
                    data[random.randrange(14, len(data))] = random.randrange(256)
            elif kind == 4:  # any kind of message from the one that was heard
                data[5] = random.randrange(5)
                for _ in range(random.randrange(8)):
                    data[random.randrange(14, len(data))] = random.randrange(256)
        try:
            mine.sendto(data, ("127.0.0.1", to))
            sent += 1
        except OSError:
            pass
    time.sleep(0.004)
print(sent, "sent,", len(heard), "greetings heard,", sum(console.believed for console in consoles), "believed")
