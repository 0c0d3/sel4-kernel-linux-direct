#!/usr/bin/env python3
"""ff-page driver: boot the root-task in QEMU with virtio-blk (Firefox
image, read-only) + virtio-net usernet, drive guest shell commands over
the serial PTY and capture the full serial log.

Usage: drive_page.py OUTLOG DISK.img COMMAND [COMMAND...]
Each COMMAND may contain '@@PATTERN': wait for PATTERN after sending.
Env: KERNEL, INITRD, TIMEOUT (per command, default 300), CMDWAIT (default 8).
"""
import os, re, select, subprocess, sys, time, fcntl

KERNEL = os.environ.get("KERNEL", "/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99")
INITRD = os.environ["INITRD"]
OUTLOG = sys.argv[1]
DISK = sys.argv[2]
CMDS = sys.argv[3:]
TIMEOUT = float(os.environ.get("TIMEOUT", "300"))

qargs = ["qemu-system-x86_64",
         "-cpu", "Nehalem,-vme,+pdpe1gb,-xsave,-xsaveopt,-xsavec,-fsgsbase,-invpcid,+syscall,+lm,enforce",
         "-smp", "1", "-display", "none", "-vga", "none", "-no-reboot",
         "-serial", "pty", "-monitor", "none", "-m", "size=3G",
         "-netdev", "user,id=net0", "-device", "virtio-net-pci,netdev=net0,id=net0",
         "-kernel", KERNEL, "-initrd", INITRD]
if os.environ.get("QEMU_GDB"):
    qargs += ["-s"]
if DISK and DISK != "-":
    qargs += ["-drive", f"file={DISK},if=none,id=ffdisk,format=raw,readonly=on",
              "-device", "virtio-blk-pci,drive=ffdisk,disable-modern=on"]
proc = subprocess.Popen(qargs, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                        stderr=subprocess.PIPE, text=True)
pts = None; err = b""; deadline = time.time() + 20
fl = fcntl.fcntl(proc.stdout.fileno(), fcntl.F_GETFL)
fcntl.fcntl(proc.stdout.fileno(), fcntl.F_SETFL, fl | os.O_NONBLOCK)
while time.time() < deadline and not pts:
    try:
        d = os.read(proc.stdout.fileno(), 4096)
        if d:
            err += d
            mm = re.search(rb"(/dev/pts/\d+)", err)
            if mm: pts = mm.group(1).decode()
    except BlockingIOError:
        pass
    time.sleep(0.1)
print("pts", pts, err.decode(errors="ignore")[:300], flush=True)
if not pts:
    proc.kill(); sys.exit(2)
fd = os.open(pts, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
out = open(OUTLOG, "wb"); buf = b""

def pump(timeout, pattern=None, label=""):
    global buf
    end = time.time() + timeout
    while time.time() < end:
        r, _, _ = select.select([fd], [], [], 0.5)
        if fd in r:
            try: data = os.read(fd, 65536)
            except OSError: data = b""
            if data:
                out.write(data); out.flush(); buf += data
        txt = buf.decode(errors="ignore")
        if pattern and pattern in txt:
            print(f"[driver] {label}: found {pattern!r}", flush=True); return True
        if proc.poll() is not None: break
    print(f"[driver] {label}: timeout waiting {pattern!r}", flush=True); return False

def send(s):
    print(">>>", s, flush=True)
    os.write(fd, (s + "\n").encode())

pump(60, "/ #", "boot-prompt")
for c in CMDS:
    buf = b""
    if "@@" in c:
        cmd, pat = c.split("@@", 1)
        send(cmd)
        pump(TIMEOUT, pat, cmd)
    else:
        send(c)
        pump(float(os.environ.get("CMDWAIT", "8")), None, c)
send("echo DRIVER_DONE_MARK")
pump(30, "DRIVER_DONE_MARK", "done")
try: os.write(fd, b"exit\n")
except OSError: pass
time.sleep(0.5)
proc.kill(); proc.wait()
print("log", OUTLOG, os.path.getsize(OUTLOG), flush=True)
