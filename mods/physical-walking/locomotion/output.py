"""Loopback-only wire format, shared with the optional TTWVR adapter."""
import math
import socket
import struct
import time

PACKET = struct.Struct("<4sQf")
PORT = 37941
TTL = 0.20


class Sender:
    def __init__(self, port=None):
        self.port = port
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM) if port else None

    def send(self, value, sample_time, *, step=False, evidence=None):
        age = time.perf_counter() - sample_time
        value = value if math.isfinite(value) and 0 <= value <= 1 and 0. <= age < TTL else 0.
        if self.sock:
            # Carry acquisition time through inference, so delayed frames cannot renew the lease.
            stamp = time.time_ns() // 1000 - int(age * 1e6) if value else time.time_ns() // 1000
            address = ("127.0.0.1", self.port)
            self.sock.sendto(PACKET.pack(b"WCL1", stamp, value), address)
            if evidence in (1, 2, 3) and 0. <= age < TTL:
                self.sock.sendto(PACKET.pack(b"WCE1", stamp, evidence), address)
            if step and value > 0.:
                self.sock.sendto(PACKET.pack(b"WCS1", stamp, value), address)
        return value

    def request_diagnostics(self):
        if self.sock:
            self.sock.sendto(b"WCD1", ("127.0.0.1", self.port))

    def close(self):
        if self.sock:
            try:
                self.send(0., time.perf_counter())
            finally:
                self.sock.close()
