#!/usr/bin/env python3
"""Boot F2+W2+TLSFIX root-task in QEMU (first-build pristine kernel +
virtio-net usernet, CPU model WITHOUT +fsgsbase), drive guest shell over
serial pty with marker-based waits, capture full serial log.
Usage: drive_tlsfix.py LOGFILE HTTPPORT TLSPORT [INITRD]
Phase 1 (optional, if HTTPPORT>0): /bin/nettest  (plain HTTP sanity)
Phase 2: /bin/tlstest (private syscall 9999 -> real OpenSSL handshake)
Waits for TLSTEST PASS/FAIL or a kernel user-exception line, then exits
early instead of burning fixed sleeps."""
import os, re, select, subprocess, sys, time, fcntl

KERNEL = "/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99"
INITRD = sys.argv[4] if len(sys.argv) > 4 else "/tmp/opencode/sel4-direct6/tlsfix/disp/out/root-task.elf"
OUTLOG = sys.argv[1]
HTTPPORT = int(sys.argv[2]) if len(sys.argv) > 2 else 0
TLSPORT = int(sys.argv[3]) if len(sys.argv) > 3 else 0

proc = subprocess.Popen([
    "qemu-system-x86_64",
    "-cpu", "qemu64,+pdpe1gb,+syscall,+lm",   # NOTE: no +fsgsbase on purpose
    "-smp", "1", "-display", "none", "-serial", "pty", "-monitor", "none",
    "-m", "size=3G",
    "-netdev", "user,id=net0", "-device", "virtio-net-pci,netdev=net0,id=net0",
    "-kernel", KERNEL, "-initrd", INITRD,
], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)

pts_path = None
deadline = time.time() + 20
errbuf = b""
flags = fcntl.fcntl(proc.stdout, fcntl.F_GETFL)
fcntl.fcntl(proc.stdout, fcntl.F_SETFL, flags | os.O_NONBLOCK)
while time.time() < deadline and not pts_path:
    try:
        chunk = os.read(proc.stdout.fileno(), 4096)
        if chunk:
            errbuf += chunk
            m = re.search(rb"(/dev/pts/\d+)", errbuf)
            if m:
                pts_path = m.group(1).decode()
    except BlockingIOError:
        time.sleep(0.1)
    if proc.poll() is not None:
        break
print("stderr:", errbuf.decode(errors="ignore")[:2000], flush=True)
if not pts_path:
    print("FATAL: no pts path; proc poll=", proc.poll(), flush=True)
    proc.kill(); sys.exit(2)
print("guest serial pts:", pts_path, flush=True)
fd = os.open(pts_path, os.O_RDWR | os.O_NONBLOCK)
out = open(OUTLOG, "wb")
out.write(f"[drive-tlsfix] kernel={KERNEL} initrd={INITRD} http_port={HTTPPORT} tls_port={TLSPORT} cpu=qemu64,+pdpe1gb,+syscall,+lm (no +fsgsbase)\n".encode()); out.flush()

buf = bytearray()
def pump_once(timeout=0.2):
    r, _, _ = select.select([fd], [], [], timeout)
    if fd in r:
        try:
            data = os.read(fd, 65536)
        except OSError:
            return False
        if data:
            buf.extend(data); out.write(data); out.flush()
    return True

def wait_for(patterns, timeout, label):
    """patterns: list of bytes. Returns matched pattern or None on timeout."""
    start = len(buf)
    end = time.time() + timeout
    while time.time() < end:
        for p in patterns:
            if bytes(buf).find(p, max(0, start - 64)) >= 0:
                print(f"[wait] {label}: matched {p!r}")
                return p
        if not pump_once(0.2):
            break
        if proc.poll() is not None:
            # drain a little then stop waiting
            pump_once(0.5)
            break
    for p in patterns:
        if bytes(buf).find(p, max(0, start - 64)) >= 0:
            return p
    print(f"[wait] {label}: TIMEOUT after {timeout}s patterns={patterns}")
    return None

def send(cmd):
    print(f">>> sending: {cmd}", flush=True)
    os.write(fd, (cmd + "\n").encode())

# Phase 0: shell prompt
wait_for([b"/ # "], 90, "shell prompt")

# Phase 1: plain-HTTP nettest (sanity that net bridge works pre-TLS)
if HTTPPORT > 0:
    send(f"/bin/nettest 10.0.2.2 {HTTPPORT} ; echo nettest-rc=$?")
    wait_for([b"NETTEST PASS", b"nettest-rc=", b"user exception"], 120, "nettest")
    wait_for([b"/ # "], 30, "prompt after nettest")

# Phase 2: TLS via guest tlstest -> dispatcher syscall 9999 -> OpenSSL
if TLSPORT > 0:
    send(f"/bin/tlstest 10.0.2.2 {TLSPORT} ; echo tlstest-rc=$?")
    wait_for([b"TLSTEST PASS", b"TLSTEST FAIL", b"tlstest-rc=", b"user exception"], 120, "tlstest")
    # give the prompt a chance to come back for the done marker
    wait_for([b"/ # "], 20, "prompt after tlstest")

send("echo TLSFIX-DRIVE-DONE")
wait_for([b"TLSFIX-DRIVE-DONE"], 20, "drive done")

out.close()
os.close(fd)
try:
    proc.terminate(); proc.wait(timeout=5)
except Exception:
    proc.kill()
print("done, log:", OUTLOG, "size:", os.path.getsize(OUTLOG), flush=True)
