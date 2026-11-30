import socket
import threading
import time
import unittest
from locomotion.relay import serve_connection, TunnelSender
from locomotion.output import PACKET, Sender


class RelayTest(unittest.TestCase):
    def test_two_hosts_watchdog_neutral_and_disconnect(self):
        with socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as udp, socket.socket() as listener:
            udp.bind(("127.0.0.1",0))
            udp.settimeout(1)
            listener.bind(("127.0.0.1",0))
            listener.listen(1)
            tx=Sender(udp.getsockname()[1])
            def run():
                conn,_=listener.accept()
                with conn:
                    try:
                        serve_connection(conn,tx)
                    except (EOFError,OSError):
                        pass
            thread=threading.Thread(target=run,daemon=True)
            thread.start()
            client=TunnelSender(listener.getsockname()[1])
            def expect(v):
                timeout=time.perf_counter()+1
                while time.perf_counter()<timeout:
                    tag,stamp,axis=PACKET.unpack(udp.recv(16))
                    self.assertEqual(tag,b"WCL1")
                    if abs(axis-v)<.001:
                        return
                self.fail(f"Never saw {v}")
            try:
                client.send(0.,time.perf_counter());expect(0.)
                client.send(.75,time.perf_counter());expect(.75)
                # Stalled camera without a neutral datagram.
                expect(0.)
                client.send(.75,time.perf_counter())
                expect(0.)
                client.send(0.,time.perf_counter());time.sleep(.06)
                client.send(.35,time.perf_counter(),step=True);expect(.35)
                tag,stamp,axis=PACKET.unpack(udp.recv(16))
                self.assertEqual(tag,b"WCS1")
                self.assertAlmostEqual(axis,.35)
            finally:
                client.close()
                thread.join(1)
                tx.close()
            self.assertFalse(thread.is_alive())
            expect(0.)
