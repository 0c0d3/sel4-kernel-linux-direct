#!/usr/bin/env python3
"""FUSION+TLS single-boot harness: pristine seL4 + fused root-task with TLS.
QEMU: serial pty (guest shell + all subsystems sequentially) + unix monitor
(screendump gpu0 / sendkey PS2 for gfx-app) + virtio-net usernet + virtio-gpu
+ host HTTP and HTTPS servers (real python http.server, TLS one wrapped in ssl).
Sequence: shell -> hello -> hello_dyn -> nettest -> wget -> tlstest ->
gfx-app (screendump/sendkey) -> ESC -> shell.
Usage: drive_fusion_tls.py LOGFILE [screendump-prefix]
"""
import os, re, select, socket, ssl, subprocess, sys, threading, time, http.server

HERE = os.path.dirname(os.path.abspath(__file__))
S = os.environ.get("FUSION_DIR", "/tmp/opencode/fusion-tls-work")
KERNEL = "/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99"
INITRD = os.environ.get("INITRD", f"{S}/proj/out/root-task.elf")
LOG = sys.argv[1] if len(sys.argv) > 1 else f"{S}/qemu-fusion-tls-boot.log"
GAP = sys.argv[2] if len(sys.argv) > 2 else os.path.splitext(LOG)[0] + "-gpu0"
MON = f"{S}/monitor-tls.sock"
CA = os.environ.get("CA_PEM", f"{HERE}/test-certs/tls_cert.pem")
KEY = os.environ.get("KEY_PEM", f"{HERE}/test-certs/tls_key.pem")
CPU = os.environ.get("FUSION_CPU", ("Nehalem,-vme,+pdpe1gb,-xsave,-xsaveopt,-xsavec,"
                                  "-fsgsbase,-invpcid,+syscall,+lm,enforce"))

def free_port():
    s = socket.socket(); s.bind(("127.0.0.1", 0)); p = s.getsockname()[1]; s.close(); return p

os.makedirs(f"{S}/webroot", exist_ok=True); os.makedirs(f"{S}/webroot_tls", exist_ok=True)
with open(f"{S}/webroot/index.html", "w") as f:
    f.write("<html><head><title>FUSION-NET-MARKER</title></head><body><h1>FUSION guest-F2/W1/W2/W3 http ok</h1><p>FUSION-NET-MARKER dns-tcp-http-plain-ok</p><p>W2-NET-MARKER</p></body></html>\n")
with open(f"{S}/webroot_tls/index.html", "w") as f:
    f.write("<html><head><title>W2-TLS-MARKER</title></head><body><h1>W2 TLS-MARKER https ok</h1><p>W2-TLS-MARKER tls-plain-ok</p></body></html>\n")

PORT = free_port()
srv = subprocess.Popen(["python3", "-m", "http.server", str(PORT), "--bind", "127.0.0.1",
                        "--directory", f"{S}/webroot"],
                       stdout=open(f"{S}/logs/httpserver.log", "wb"), stderr=subprocess.STDOUT)

# HTTPS server (real python http.server wrapped in ssl, same cert as embedded CA)
TLSPORT = free_port()
class Q(http.server.SimpleHTTPRequestHandler):
    def __init__(self, *a, **kw): super().__init__(*a, directory=f"{S}/webroot_tls", **kw)
    def log_message(self, fmt, *args):
        open(f"{S}/logs/httpsserver.log", "a").write((fmt % args) + "\n")
httpd = http.server.HTTPServer(("127.0.0.1", TLSPORT), Q)
ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
ctx.load_cert_chain(CA, KEY)
httpd.socket = ctx.wrap_socket(httpd.socket, server_side=True)
threading.Thread(target=httpd.serve_forever, daemon=True).start()
time.sleep(1)
print(f"http server on 127.0.0.1:{PORT} pid={srv.pid}; https on {TLSPORT}", flush=True)

try: os.unlink(MON)
except FileNotFoundError: pass
cmd = ["qemu-system-x86_64", "-cpu", CPU, "-smp", "1", "-display", "none",
       "-serial", "pty", "-monitor", f"unix:{MON},server,nowait", "-no-reboot",
       "-m", "size=3G", "-vga", "none", "-device", "virtio-gpu-pci,id=gpu0",
       "-netdev", "user,id=net0", "-device", "virtio-net-pci,netdev=net0,id=net0",
       "-kernel", KERNEL, "-initrd", INITRD]
print("+", " ".join(cmd), flush=True)
proc = subprocess.Popen(cmd, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                        stderr=subprocess.PIPE, text=True)
import fcntl
flags = fcntl.fcntl(proc.stdout, fcntl.F_GETFL)
fcntl.fcntl(proc.stdout, fcntl.F_SETFL, flags | os.O_NONBLOCK)
pts = None; errbuf = b""; t0 = time.time()
while time.time() - t0 < 20 and not pts:
    try:
        c = os.read(proc.stdout.fileno(), 4096)
        if c:
            errbuf += c
            m = re.search(rb"(/dev/pts/\d+)", errbuf)
            if m: pts = m.group(1).decode()
    except BlockingIOError:
        time.sleep(0.1)
    if proc.poll() is not None: break
print("qemu stderr:", errbuf.decode(errors="ignore")[:2000], flush=True)
if not pts:
    print("FATAL no pts poll=", proc.poll(), flush=True); proc.kill(); sys.exit(2)
print("guest serial pts:", pts, flush=True)
fd = os.open(pts, os.O_RDWR | os.O_NONBLOCK)
logf = open(LOG, "wb")
logf.write(f"[drive_fusion_tls] kernel={KERNEL} initrd={INITRD} http_port={PORT} tls_port={TLSPORT} screendump={GAP}\n".encode()); logf.flush()

state = {"buf": b"", "stop": False}
def pump_thread():
    while not state["stop"]:
        r, _, _ = select.select([fd], [], [], 0.2)
        if fd in r:
            try: data = os.read(fd, 65536)
            except OSError: break
            if data:
                state["buf"] += data; logf.write(data); logf.flush()
threading.Thread(target=pump_thread, daemon=True).start()

def wait_for(marker, timeout, name=""):
    t0 = time.time()
    while time.time() - t0 < timeout:
        if marker.encode() in state["buf"]: return True
        if proc.poll() is not None: return False
        time.sleep(0.3)
    print(f"TIMEOUT waiting {name or marker!r} after {timeout}s", flush=True)
    return False

def wait_either(markers, timeout, name=""):
    t0 = time.time()
    while time.time() - t0 < timeout:
        for m in markers:
            if m.encode() in state["buf"]: return m
        if proc.poll() is not None: return None
        time.sleep(0.3)
    print(f"TIMEOUT waiting any of {markers} ({name})", flush=True); return None

def send(c, settle=0.4):
    print(f">>> {c}", flush=True)
    try: os.write(fd, (c + "\n").encode())
    except OSError as e: print("send failed (qemu gone?):", e, flush=True)
    time.sleep(settle)

class Monitor:
    def __init__(self, path):
        for _ in range(60):
            if os.path.exists(path): break
            time.sleep(0.5)
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.settimeout(15); self.sock.connect(path); self.buf = b""
        self._prompt()
    def _prompt(self):
        self.sock.settimeout(15)
        while b"(qemu)" not in self.buf:
            d = self.sock.recv(4096)
            if not d: break
            self.buf += d
        out = self.buf.decode(errors="replace"); self.buf = b""; return out
    def cmd(self, c):
        print(f"[mon] {c}", flush=True)
        self.sock.sendall((c + "\n").encode()); return self._prompt()
    def close(self):
        try: self.sock.close()
        except OSError: pass

results = {}
ok = wait_for("/ #", 150, "shell prompt")
print("shell prompt:", ok, flush=True); results["shell"] = ok
if ok:
    send("hello; echo FUSION-HELLO-RC=$?")
    results["hello"] = wait_for("FUSION-HELLO-RC=0", 25, "hello rc0")
    send("hello_dyn; echo FUSION-DYN-RC=$?")
    okdyn = wait_for("FUSION-DYN-RC=42", 40, "hello_dyn rc42")
    results["hello_dyn"] = okdyn and b"hello from dynamic glibc binary" in state["buf"]
    send(f"/bin/nettest 10.0.2.2 {PORT}; echo FUSION-NETTEST-RC=$?")
    results["nettest"] = (wait_either(["NETTEST PASS","NETTEST FAIL"], 90, "nettest") == "NETTEST PASS")
    send(f"wget -q -O - http://localhost:{PORT}/; echo FUSION-WGET-RC=$?")
    okw = (wait_either(["FUSION-WGET-RC=0","FUSION-WGET-RC="], 60, "wget") == "FUSION-WGET-RC=0")
    results["wget"] = okw and b"FUSION-NET-MARKER" in state["buf"]
    # TLS via guest tlstest -> dispatcher syscall 9999 -> OpenSSL handshake
    send(f"/bin/tlstest 10.0.2.2 {TLSPORT}; echo FUSION-TLSTEST-RC=$?")
    tlsres = wait_either(["TLSTEST PASS","TLSTEST FAIL","FUSION-TLSTEST-RC=", "user exception"], 150, "tlstest")
    wait_for("FUSION-TLSTEST-RC=", 20, "tlstest rc")
    results["tls"] = (tlsres == "TLSTEST PASS")
    # graphics foreground: launch, screendump while running, sendkey, ESC-quit
    try:
        mon = Monitor(MON)
        send("gfx-app", 1.0)
        okready = wait_for("GFXAPP_READY", 90, "GFXAPP_READY")
        results["gfx_ready"] = okready
        time.sleep(2.0)
        mon.cmd(f"screendump {GAP}-1.ppm gpu0"); time.sleep(1.0)
        if os.path.exists(f"{GAP}-1.ppm"):
            print("screendump1 size:", os.path.getsize(f"{GAP}-1.ppm"), flush=True)
        for k in ("right", "right", "down"):
            mon.cmd(f"sendkey {k}"); time.sleep(0.6)
        time.sleep(2.0)
        mon.cmd(f"screendump {GAP}-2.ppm gpu0"); time.sleep(1.0)
        if os.path.exists(f"{GAP}-2.ppm"):
            print("screendump2 size:", os.path.getsize(f"{GAP}-2.ppm"), flush=True)
        mon.cmd("sendkey esc"); time.sleep(0.8)
        results["gfx_esc"] = wait_for("GFXAPP: ESC received", 30, "gfx ESC exit")
        send("echo FUSION-AFTER-GFX", 0.5)
        results["shell_after_gfx"] = wait_for("FUSION-AFTER-GFX", 30, "echo after gfx")
        send("echo FUSION-ALL-DONE", 0.5)
        wait_for("FUSION-ALL-DONE", 15, "all done")
        mon.cmd("quit"); mon.close()
    except Exception as e:
        print("monitor/gfx error:", repr(e), flush=True)
        results.setdefault("gfx_exc", False)
print("RESULTS:", results, flush=True)
need = ("shell","hello","hello_dyn","nettest","wget","tls","gfx_ready","gfx_esc")
print("ALL_PASS:", all(results.get(k) for k in need), flush=True)
state["stop"] = True; time.sleep(0.5)
logf.close(); os.close(fd)
try:
    proc.terminate(); proc.wait(timeout=6)
except Exception:
    proc.kill()
srv.terminate(); httpd.shutdown()
print("done log:", LOG, "size:", os.path.getsize(LOG), "qemu rc:", proc.returncode, flush=True)
sys.exit(0 if all(results.get(k) for k in need) else 1)
