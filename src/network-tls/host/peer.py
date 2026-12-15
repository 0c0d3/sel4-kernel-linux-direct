#!/usr/bin/env python3
"""Ethernet peer for host-testing the userspace tcpip_min guest stack.

Honest scope: this is the *other end of the wire*, not the guest stack.
The guest (C code under test) sends real Ethernet/ARP/IPv4/UDP/TCP frames
over a Unix socket here. This peer:
  - answers ARP for 10.0.2.2 (gateway) and 10.0.2.3 (DNS),
  - forwards the guest's DNS UDP payload to the host resolver
    (127.0.0.53:53) and wraps the real reply back into a frame,
  - terminates ONE guest TCP connection server-side (SYN-ACK/ACK/FIN,
    checksums, seq tracking) and bridges its byte stream to a REAL TCP
    connection to a host server (python http.server / https server on
    127.0.0.1:<ephemeral>). Bytes the guest prints therefore originate
    from that real server, not from a canned string in this file.

No TAP, no root, no guest kernel involved. SPDX-Licence: MIT
"""
import argparse, socket, struct, sys, threading, time

PEER_MAC = bytes([0x52, 0x55, 0x0A, 0x00, 0x02, 0x02])
GW_IP = "10.0.2.2"; DNS_IP = "10.0.2.3"

def csum(data):
    if len(data) % 2: data += b"\x00"
    s = sum(struct.unpack("!%dH" % (len(data)//2), data))
    while s >> 16: s = (s & 0xFFFF) + (s >> 16)
    return (~s) & 0xFFFF

def ipb(s): return socket.inet_aton(s)
def eth(dst, src, typ, payload):
    return dst + src + struct.pack("!H", typ) + payload

class Peer:
    def __init__(self, conn, http_port, tls_port):
        self.c = conn; self.wlock = threading.Lock()
        self.http_port = http_port; self.tls_port = tls_port
        self.client_mac = None; self.client_ip = None; self.client_port = None
        self.up = None; self.peer_isn = 0x5100; self.snd_nxt = self.peer_isn
        self.rcv_nxt = 0; self.est = False; self.fin_sent = False
        self.dns_sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.dns_sock.settimeout(5.0)
        try:
            self.host_dns = open("/etc/resolv.conf").read().split("nameserver ")[1].split()[0]
        except Exception:
            self.host_dns = "127.0.0.53"
        print(f"[peer] host dns={self.host_dns} http_port={http_port} tls_port={tls_port}", flush=True)

    def send_frame(self, f):
        with self.wlock:
            self.c.sendall(struct.pack("!I", len(f)) + f)
        print(f"[peer] -> frame len={len(f)} type=0x{struct.unpack('!H', f[12:14])[0]:04x}", flush=True)

    def send_ip(self, proto, payload, src_ip, dst_ip):
        total = 20 + len(payload)
        hdr = struct.pack("!BBHHHBBH4s4s", 0x45, 0, total, 0x4242, 0, 64, proto, 0, ipb(src_ip), ipb(dst_ip))
        hdr = hdr[:10] + struct.pack("!H", csum(hdr)) + hdr[12:]
        self.send_frame(eth(self.client_mac, PEER_MAC, 0x0800, hdr + payload))

    def send_udp(self, payload, src_ip, sport, dport):
        udp_len = 8 + len(payload)
        pseudo = ipb(src_ip) + ipb(self.client_ip) + struct.pack("!BBH", 0, 17, udp_len)
        udp0 = struct.pack("!HHHH", sport, dport, udp_len, 0)
        cs = csum(pseudo + udp0 + payload) or 0xFFFF
        self.send_ip(17, struct.pack("!HHHH", sport, dport, udp_len, cs) + payload, src_ip, self.client_ip)

    def send_tcp(self, flags, payload=b"", server_ip=None):
        seq = self.snd_nxt; ack = self.rcv_nxt
        tcp_len = 20 + len(payload)
        pseudo = ipb(server_ip or GW_IP) + ipb(self.client_ip) + struct.pack("!BBH", 0, 6, tcp_len)
        hdr = struct.pack("!HHIIHHHH", self.server_port, self.client_port, seq & 0xFFFFFFFF,
                          ack & 0xFFFFFFFF, (5 << 12) | flags, 4096, 0, 0)
        cs = csum(pseudo + hdr + payload)
        seg = hdr[:16] + struct.pack("!H", cs) + hdr[18:] + payload
        print(f"[peer] -> tcp flags=0x{flags:02x} seq={seq} ack={ack} plen={len(payload)}", flush=True)
        self.send_ip(6, seg, server_ip or GW_IP, self.client_ip)
        if payload: self.snd_nxt += len(payload)
        if flags & 0x02: self.snd_nxt += 1  # SYN consume 1 seq (bug fix iter2)
        if flags & 0x01: self.snd_nxt += 1; self.fin_sent = True

    def upstream_pump(self):
        try:
            while True:
                data = self.up.recv(1024)
                if not data: break
                print(f"[peer] upstream->guest {len(data)}B", flush=True)
                self.send_tcp(0x18, data)
        except Exception as e:
            print(f"[peer] upstream_pump end: {e}", flush=True)
        try: self.send_tcp(0x11)
        except Exception: pass

    def handle(self, f):
        if len(f) < 14: return
        typ = struct.unpack("!H", f[12:14])[0]
        src_mac = f[6:12]
        if typ == 0x0806 and len(f) >= 42:  # ARP
            arp = f[14:42]; op = struct.unpack("!H", arp[6:8])[0]
            spa = socket.inet_ntoa(arp[14:18]); tpa = socket.inet_ntoa(arp[24:28])
            self.client_mac = src_mac; self.client_ip = spa
            print(f"[peer] ARP op={op} spa={spa} tpa={tpa}", flush=True)
            if op == 1 and tpa in (GW_IP, DNS_IP):
                reply = struct.pack("!HHBBH", 1, 0x0800, 6, 4, 2) + PEER_MAC + ipb(tpa) + src_mac + ipb(spa)
                self.send_frame(eth(src_mac, PEER_MAC, 0x0806, reply))
            return
        if typ != 0x0800 or len(f) < 34: return
        ip = f[14:]; ihl = (ip[0] & 0xF) * 4; total = struct.unpack("!H", ip[2:4])[0]
        ip = ip[:total]; proto = ip[9]
        src_ip = socket.inet_ntoa(ip[12:16]); dst_ip = socket.inet_ntoa(ip[16:20])
        self.client_mac = src_mac; self.client_ip = src_ip
        if proto == 17:  # UDP -> real host DNS
            udp = ip[ihl:]; sport, dport, ulen = struct.unpack("!HHH", udp[:6])
            payload = udp[8:ulen]
            print(f"[peer] UDP {src_ip}:{sport} -> {dst_ip}:{dport} len={len(payload)}", flush=True)
            if dport == 53:
                try:
                    self.dns_sock.sendto(payload, (self.host_dns, 53))
                    resp, _ = self.dns_sock.recvfrom(2048)
                    print(f"[peer] DNS reply {len(resp)}B from host resolver", flush=True)
                    self.send_udp(resp, dst_ip, 53, sport)
                except Exception as e:
                    print(f"[peer] DNS forward FAIL: {e}", flush=True)
            return
        if proto == 6:  # TCP server side, single connection
            tcp = ip[ihl:]; sport, dport = struct.unpack("!HH", tcp[:4])
            seq, ack = struct.unpack("!II", tcp[4:12]); hl = (tcp[12] >> 4) * 4
            flags = tcp[13]; payload = tcp[hl:]
            print(f"[peer] TCP {src_ip}:{sport}->{dst_ip}:{dport} flags=0x{flags:02x} seq={seq} ack={ack} plen={len(payload)}", flush=True)
            self.server_port = dport; self.server_ip = dst_ip
            if flags & 0x02 and not (flags & 0x10):  # SYN
                self.client_port = sport; self.rcv_nxt = seq + 1
                target = self.tls_port if dport == self.tls_port else self.http_port
                # guest addresses server as 10.0.2.2:<http_port>; tls mode uses dst port == tls_port marker
                self.up = socket.create_connection(("127.0.0.1", target), timeout=5)
                self.up.settimeout(10.0)
                threading.Thread(target=self.upstream_pump, daemon=True).start()
                self.snd_nxt = self.peer_isn
                self.send_tcp(0x12, server_ip=dst_ip)
                return
            if payload:
                self.rcv_nxt = seq + len(payload)
                if self.up: self.up.sendall(payload)
                print(f"[peer] guest->upstream {len(payload)}B", flush=True)
                self.send_tcp(0x10, server_ip=dst_ip)  # ACK data (seq=snd_nxt, ack=rcv_nxt)
                return
            if flags & 0x01:  # FIN
                self.rcv_nxt = seq + 1
                self.send_tcp(0x10, server_ip=dst_ip)
                return
            # plain ACK: ignore (snd_una tracking not needed locally)

def read_exact(conn, n):
    buf = b""
    while len(buf) < n:
        ch = conn.recv(n - len(buf))
        if not ch: raise EOFError
        buf += ch
    return buf

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--unix", required=True); ap.add_argument("--http-port", type=int, required=True)
    ap.add_argument("--tls-port", type=int, default=0)
    a = ap.parse_args()
    import os
    try: os.unlink(a.unix)
    except FileNotFoundError: pass
    srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM); srv.bind(a.unix); srv.listen(1)
    print(f"[peer] listening unix={a.unix}", flush=True)
    conn, _ = srv.accept()
    print("[peer] guest connected", flush=True)
    p = Peer(conn, a.http_port, a.tls_port)
    try:
        while True:
            (ln,) = struct.unpack("!I", read_exact(conn, 4))
            frame = read_exact(conn, ln)
            p.handle(frame)
            if p.fin_sent and not p.up:
                break
    except EOFError:
        print("[peer] guest EOF", flush=True)
    time.sleep(0.3)

if __name__ == "__main__":
    main()
