#!/usr/bin/env python3
"""Drive QEMU guest serial via -serial pty.

Env: INITRD (root-task.elf), KERNEL, OUTLOG (argv1), BOOT_WAIT sec,
CMDS_CSV override. Default commands: hello_dyn first (the criterion),
status echo, uname_dyn, status echo, static sanity (hello), exit.
"""
import os, re, select, subprocess, sys, time

KERNEL = os.environ.get("KERNEL",
    "/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99")
INITRD = os.environ.get("INITRD", "out/root-task.elf")
OUTLOG = sys.argv[1] if len(sys.argv) > 1 else "out/qemu-loader-boot.log"
BOOT_WAIT = float(os.environ.get("BOOT_WAIT", "14"))
CMDS = os.environ.get("CMDS_CSV",
    "hello_dyn,echo status_hello=$?,uname_dyn,echo status_uname=$?,hello_nopie,echo status_nopie=$?,hello,uname -a,echo done_static").split(",")

proc = subprocess.Popen([
    "qemu-system-x86_64",
    "-cpu", "Nehalem,-vme,+pdpe1gb,-xsave,-xsaveopt,-xsavec,-fsgsbase,-invpcid,+syscall,+lm,enforce",
    "-smp", "1", "-display", "none", "-serial", "pty", "-monitor", "none",
    "-m", "size=3G", "-kernel", KERNEL, "-initrd", INITRD,
], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)

pts_path = None
deadline = time.time() + 15
import fcntl
flags = fcntl.fcntl(proc.stdout, fcntl.F_GETFL)
fcntl.fcntl(proc.stdout, fcntl.F_SETFL, flags | os.O_NONBLOCK)
errbuf = b""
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
    print("FATAL: no pts path; proc poll=", proc.poll())
    proc.kill(); sys.exit(2)
print("guest serial pts:", pts_path, flush=True)
fd = os.open(pts_path, os.O_RDWR | os.O_NONBLOCK)
out = open(OUTLOG, "wb")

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
        if proc.poll() is not None:
            # drain a bit then stop
            pass

pump(BOOT_WAIT)
for i, cmd in enumerate(CMDS):
    cmd = cmd.strip()
    if not cmd:
        continue
    print(f">>> sending: {cmd}", flush=True)
    os.write(fd, (cmd + "\n").encode())
    pump(6)
print(">>> sending: exit", flush=True)
os.write(fd, b"exit\n")
pump(6)
print(">>> sending: echo back-from-respawn", flush=True)
os.write(fd, b"echo back-from-respawn\n")
pump(4)
print(">>> sending: exit (respawned shell)", flush=True)
os.write(fd, b"exit\n")
pump(4)
out.close()
os.close(fd)
try:
    proc.terminate()
    proc.wait(timeout=5)
except Exception:
    proc.kill()
print("done, log:", OUTLOG, "size:", os.path.getsize(OUTLOG), flush=True)
