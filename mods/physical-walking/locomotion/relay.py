"""Optional two-PC route over an SSH loopback forward, independent of clock sync."""
import argparse
import secrets
import socket
import struct
import threading
import time

from .output import PORT, TTL, Sender

TUNNEL_PORT = 37942
STEP_CAPABILITY = 1 << 63
QUERY = struct.Struct("<Q")
ANSWER = struct.Struct("<4sQff")


def read_exact(conn, length):
    data = bytearray()
    while len(data) < length:
        chunk = conn.recv(length-len(data))
        if not chunk:
            raise EOFError
        data.extend(chunk)
    return data


def serve_connection(conn, sender):
    # The game host starts each request, and charges the entire round trip to
    # sample age. A buffered reply cannot renew movement after a network stall.
    conn.settimeout(TTL)
    conn.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    token = STEP_CAPABILITY | secrets.randbits(48)
    try:
        while True:
            token += 1
            start = time.perf_counter()
            conn.sendall(QUERY.pack(token))
            tag, received, value, age = ANSWER.unpack(read_exact(conn, ANSWER.size))
            if tag not in (b"WCR1", b"WCS1") or received != token or not 0 <= age < TTL:
                sender.send(0., time.perf_counter())
            else:
                sender.send(value, start-age, step=tag == b"WCS1")
            time.sleep(max(0., 1/60-(time.perf_counter()-start)))
    finally:
        sender.send(0., time.perf_counter())


class TunnelSender:
    def __init__(self, port=TUNNEL_PORT):
        self.port = port
        self.stop = threading.Event()
        self.latest = (0., time.perf_counter(), False)
        self.lock = threading.Lock()
        self.connected = False
        self.thread = threading.Thread(target=self._run, daemon=True)
        self.thread.start()

    def send(self, value, stamp, *, step=False):
        with self.lock:
            self.latest = (value, stamp, step)
        return value if self.connected and 0. <= time.perf_counter()-stamp < TTL else 0.

    def _run(self):
        while not self.stop.is_set():
            try:
                with socket.create_connection(("127.0.0.1",self.port),timeout=.3) as conn:
                    conn.settimeout(.45)
                    conn.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
                    need_neutral = True
                    last_step = None
                    self.connected = True
                    while not self.stop.is_set():
                        token, = QUERY.unpack(read_exact(conn, QUERY.size))
                        with self.lock:
                            value, stamp, step = self.latest
                        age = time.perf_counter()-stamp
                        if not 0. <= age < TTL:
                            need_neutral = True
                        elif value == 0.:
                            need_neutral = False
                        tag = b"WCR1"
                        if step and value > 0. and not need_neutral and token & STEP_CAPABILITY and stamp != last_step:
                            tag, last_step = b"WCS1", stamp
                        conn.sendall(ANSWER.pack(tag,token,0. if need_neutral else value,age))
            except (OSError, EOFError):
                pass
            finally:
                self.connected = False
            self.stop.wait(.25)

    def close(self):
        self.send(0.,time.perf_counter())
        self.stop.set()
        self.thread.join(.6)


def main():
    parser=argparse.ArgumentParser()
    parser.add_argument("--port", type=int, default=TUNNEL_PORT)
    parser.add_argument("--udp-port", type=int, default=PORT)
    args=parser.parse_args()
    sender=Sender(args.udp_port)
    try:
        with socket.socket(socket.AF_INET,socket.SOCK_STREAM) as listener:
            listener.bind(("127.0.0.1",args.port))
            listener.listen(1)
            print(f"Waiting for tracker on loopback TCP {args.port}",flush=True)
            while True:
                conn,_=listener.accept()
                with conn:
                    try:
                        serve_connection(conn,sender)
                    except (OSError,EOFError):
                        pass
    finally:
        sender.close()


if __name__=="__main__":
    main()
