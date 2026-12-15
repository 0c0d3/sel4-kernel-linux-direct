#!/usr/bin/env python3
"""Marionette client for Firefox running on seL4 (host side, stdlib only).

Wire format ("marionette", protocol v3):  <len>:<json>
  - hello      (server -> client): {"applicationType": "gecko", "marionetteProtocol": 3}
  - command    (client -> server): [0, id, name, params]
  - response   (server -> client): [1, id, error, result]

Why a relay: Firefox's Marionette server socket is created with
nsIServerSocket.LoopbackOnly (it binds 127.0.0.1), and the guest network
bridge (F5 tcpip_min inside the seL4 root task) is a TCP *client* only --
it has no listen/accept on the wire, so QEMU slirp hostfwd cannot reach
the guest listener.  The guest dispatcher therefore turns
bind(127.0.0.1)/listen()/accept() into a reverse tunnel: on accept it
opens an ordinary outbound TCP connection to this process.  This script
pairs that tunnel with the local client socket:

    client (this script) <-> 127.0.0.1:2828 <relay> 0.0.0.0:2830 <-> guest tunnel

Usage:
  marionette_client.py --out shot.png [--url URL] [--timeout 900]
"""

import argparse
import base64
import hashlib
import json
import socket
import struct
import sys
import threading
import time

CLIENT_PORT = 2828
TUNNEL_PORT = 2830
DEFAULT_URL = ("data:text/html,"
               "<html><body style='background:%23203a5f;color:%23ffd166;"
               "font-family:sans-serif;padding:40px'>"
               "<h1>Firefox on seL4</h1>"
               "<p id='p'>Marionette screenshot over the seL4 personality.</p>"
               "<div style='width:320px;height:120px;background:%2306d6a0'></div>"
               "</body></html>")


def log(msg):
    print("[marionette] " + msg, flush=True)


class Relay:
    """Pairs the local Marionette client with the guest reverse tunnel."""

    def __init__(self, client_port=CLIENT_PORT, tunnel_port=TUNNEL_PORT):
        self.client_port = client_port
        self.tunnel_port = tunnel_port
        self.lsock = None
        self.tsock = None
        self.thread = None
        self.error = None

    def start(self):
        self.lsock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.lsock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.lsock.bind(("127.0.0.1", self.client_port))
        self.lsock.listen(1)
        self.tsock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.tsock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.tsock.bind(("0.0.0.0", self.tunnel_port))
        self.tsock.listen(1)
        log(f"relay listening: client 127.0.0.1:{self.client_port} "
            f"tunnel 0.0.0.0:{self.tunnel_port}")

    def pair(self, timeout):
        """Accept the local client and the guest tunnel, then pump both ways."""
        def work():
            try:
                self.lsock.settimeout(timeout)
                c, ca = self.lsock.accept()
                log(f"relay: local client from {ca[0]}:{ca[1]}")
                self.tsock.settimeout(timeout)
                t, ta = self.tsock.accept()
                log(f"relay: guest tunnel from {ta[0]}:{ta[1]}")
                for a, b, tag in ((c, t, "c->g"), (t, c, "g->c")):
                    th = threading.Thread(target=self._pump, args=(a, b, tag),
                                          daemon=True)
                    th.start()
            except Exception as e:  # noqa: BLE001 - report, main thread times out
                self.error = e
                log(f"relay error: {e!r}")
        self.thread = threading.Thread(target=work, daemon=True)
        self.thread.start()

    @staticmethod
    def _pump(src, dst, tag):
        try:
            while True:
                data = src.recv(65536)
                if not data:
                    break
                dst.sendall(data)
        except OSError:
            pass
        finally:
            try:
                dst.shutdown(socket.SHUT_WR)
            except OSError:
                pass


class Transport:
    def __init__(self, sock):
        self.sock = sock
        self.buf = b""

    def recv_packet(self):
        while b":" not in self.buf:
            d = self.sock.recv(65536)
            if not d:
                raise EOFError("marionette connection closed")
            self.buf += d
        head, _, rest = self.buf.partition(b":")
        n = int(head)
        self.buf = rest
        while len(self.buf) < n:
            d = self.sock.recv(65536)
            if not d:
                raise EOFError("marionette connection closed in packet")
            self.buf += d
        payload, self.buf = self.buf[:n], self.buf[n:]
        return json.loads(payload.decode())

    def send_packet(self, obj):
        data = json.dumps(obj).encode()
        self.sock.sendall(str(len(data)).encode() + b":" + data)


class MarionetteError(RuntimeError):
    def __init__(self, err):
        self.detail = err
        super().__init__(json.dumps(err))


class Marionette:
    def __init__(self, sock):
        self.t = Transport(sock)
        self.next_id = 1

    def recv_hello(self):
        hello = self.t.recv_packet()
        log(f"hello: {hello}")
        if hello.get("marionetteProtocol") != 3:
            log(f"WARNING unexpected protocol {hello.get('marionetteProtocol')}")
        return hello

    def command(self, name, params=None):
        cid = self.next_id
        self.next_id += 1
        log(f"-> {name} id={cid} params={json.dumps(params)[:300]}")
        self.t.send_packet([0, cid, name, params if params is not None else {}])
        while True:
            msg = self.t.recv_packet()
            if isinstance(msg, list) and msg and msg[0] == 1 and msg[1] == cid:
                if msg[2]:
                    log(f"<- {name} id={cid} ERROR {json.dumps(msg[2])[:500]}")
                    raise MarionetteError(msg[2])
                log(f"<- {name} id={cid} ok {json.dumps(msg[3])[:300]}")
                return msg[3]
            log(f"<- unrelated packet {json.dumps(msg)[:300]}")


def png_info(png):
    if png[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("not a PNG (bad signature)")
    w, h = struct.unpack(">II", png[16:24])
    return w, h


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--url", default=DEFAULT_URL)
    ap.add_argument("--out", default="shot.png")
    ap.add_argument("--timeout", type=float, default=1800)
    ap.add_argument("--client-port", type=int, default=CLIENT_PORT)
    ap.add_argument("--tunnel-port", type=int, default=TUNNEL_PORT)
    ap.add_argument("--keep", action="store_true", help="do not quit Firefox")
    args = ap.parse_args()

    deadline = time.time() + args.timeout
    relay = Relay(args.client_port, args.tunnel_port)
    relay.start()

    # Local client socket first; the relay accepts it when the guest tunnels in.
    sock = socket.create_connection(("127.0.0.1", args.client_port), timeout=10)
    sock.settimeout(args.timeout)
    relay.pair(args.timeout)

    try:
        m = Marionette(sock)
        m.recv_hello()
        # Marionette's NewSession takes the capabilities object flat
        # (GeckoDriver.newSession passes cmd.parameters to WebDriverSession).
        m.command("WebDriver:NewSession", {})
        m.command("WebDriver:Navigate", {"url": args.url})
        b64 = m.command("WebDriver:TakeScreenshot", {"full": False})
        png = base64.b64decode(b64)
        w, h = png_info(png)
        with open(args.out, "wb") as f:
            f.write(png)
        digest = hashlib.sha256(png).hexdigest()
        log(f"PNG saved {args.out}: {len(png)} bytes {w}x{h} sha256={digest}")
        if not args.keep:
            try:
                m.command("Marionette:Quit", {"flags": ["eForceQuit"]})
            except Exception as e:  # noqa: BLE001 - connection dies on quit
                log(f"quit: {e!r} (expected when Firefox exits)")
        return 0
    except Exception as e:  # noqa: BLE001 - top-level report
        log(f"FAILED: {e!r}")
        if getattr(e, "detail", None):
            log(f"detail: {json.dumps(e.detail)}")
        return 1
    finally:
        try:
            sock.close()
        except OSError:
            pass


if __name__ == "__main__":
    sys.exit(main())
