#!/usr/bin/env python3
"""Boot F2+W2 root-task in QEMU (first-build pristine kernel + virtio-net
usernet), drive guest shell over serial pty, capture full serial log.
Usage: drive_net.py LOGFILE HTTPPORT CMDSNK   (CMDSNK: 1=nettest only,
2=nettest+wget numeric, 3=+wget localhost, 4=https wget placeholder)"""
import os, re, select, subprocess, sys, time

KERNEL = "/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99"
INITRD = "/tmp/opencode/sel4-direct5/network-int/disp/out/root-task.elf"
OUTLOG = sys.argv[1]
HTTPPORT = int(sys.argv[2])
SET = sys.argv[3] if len(sys.argv) > 3 else "1"
TLSPORT = int(sys.argv[4]) if len(sys.argv) > 4 else 0

CMDS = [f"/bin/nettest 10.0.2.2 {HTTPPORT}"]
if SET in ("2", "3", "4"):
    CMDS += [f"wget -q -O - http://10.0.2.2:{HTTPPORT}/ ; echo wget-num-rc=$?"]
if SET in ("3", "4"):
    CMDS += [f"wget -q -O - http://localhost:{HTTPPORT}/ ; echo wget-lh-rc=$?"]
if SET == "5":
    CMDS += [f"wget -q -O - http://10.0.2.2:{HTTPPORT}/ ; echo wget-num-rc=$?",
             f"wget -q -O - http://localhost:{HTTPPORT}/ ; echo wget-lh-rc=$?",
             f"/bin/tlstest 10.0.2.2 {TLSPORT} ; echo tlstest-rc=$?"]
CMDS += ["echo W2-DRIVE-DONE"]

proc = subprocess.Popen([
    "qemu-system-x86_64",
    "-cpu", "qemu64,+fsgsbase,+pdpe1gb,+syscall,+lm",
    "-smp", "1", "-display", "none", "-serial", "pty", "-monitor", "none",
    "-m", "size=3G",
    "-netdev", "user,id=net0", "-device", "virtio-net-pci,netdev=net0,id=net0",
    "-kernel", KERNEL, "-initrd", INITRD,
], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)

pts_path = None
deadline = time.time() + 20
errbuf = b""
import fcntl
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
out.write(f"[drive] kernel={KERNEL} initrd={INITRD} http_port={HTTPPORT} cmdset={SET} cmds={CMDS}\n".encode()); out.flush()

def pump(seconds):
    end = time.time() + seconds
    while time.time() < end:
        r, _, _ = select.select([fd], [], [], 0.2)
        if fd in r:
            try:
                data = os.read(fd, 65536)
            except OSError:
                break
            if data:
                out.write(data); out.flush()

pump(14)
for i, cmd in enumerate(CMDS):
    print(f">>> sending: {cmd}", flush=True)
    os.write(fd, (cmd + "\n").encode())
    pump(30 if i == 0 else 18)
out.close()
os.close(fd)
try:
    proc.terminate(); proc.wait(timeout=5)
except Exception:
    proc.kill()
print("done, log:", OUTLOG, "size:", os.path.getsize(OUTLOG), flush=True)
