"""Stands in for a VPN's program.
tunnel.py carry INTERFACE HERE THERE     carries what a tun interface is given to the same program at the other address, over UDP
tunnel.py status SOCKET ADDRESS...       answers as Tailscale's local API does, with the devices that are online"""
import fcntl
import json
import os
import select
import socket
import struct
import sys

if sys.argv[1] == "carry":
    tun = os.open("/dev/net/tun", os.O_RDWR)
    fcntl.ioctl(tun, 0x400454CA, struct.pack("16sH22x", sys.argv[2].encode(), 0x1001))  # TUNSETIFF: IFF_TUN | IFF_NO_PI
    wire = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    wire.bind((sys.argv[3], 5000))
    while True:
        for each in select.select([tun, wire], [], [])[0]:
            try:
                if each == tun:
                    wire.sendto(os.read(tun, 65536), (sys.argv[4], 5000))
                else:
                    os.write(tun, wire.recv(65536))
            except OSError:
                pass
else:
    door = socket.socket(socket.AF_UNIX)
    door.bind(sys.argv[2])
    door.listen()
    peers = {f"nodekey:{i}": {"HostName": 'an "odd" }name{', "TailscaleIPs": [ip, "fd7a:115c:a1e0::1"], "Tags": None, "Online": True}
             for i, ip in enumerate(sys.argv[3:])}
    peers["nodekey:off"] = {"TailscaleIPs": ["10.9.0.2"], "Online": False}
    while True:
        caller, _ = door.accept()
        caller.recv(4096)
        caller.sendall(b"HTTP/1.0 200 OK\r\nContent-Type: application/json\r\n\r\n" + json.dumps({"TUN": True, "Peer": peers}).encode())
        caller.close()
