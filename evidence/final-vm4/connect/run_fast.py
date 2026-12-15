#!/usr/bin/env python3
"""ff-shmcap driver: boot the seL4 root task with the Firefox image, send one
guest command and stop QEMU at a terminal marker:
  - "Segmentation fault" (Firefox died; the dispatcher census is already out)
  - ZM_GECKO_STALL_END  (stall dump complete)
  - ZM_PNG_DONE        (Firefox produced a PNG)
Env: KERNEL, INITRD, TIMEOUT (global, default 1800), DISK.
"""
import os, re, select, subprocess, sys, time, fcntl

KERNEL = os.environ.get("KERNEL", "/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99")
INITRD = os.environ["INITRD"]
OUTLOG = sys.argv[1]
DISK = os.environ.get("DISK", "/tmp/opencode/sel4-direct7/ff-fs/work/img/firefox.img")
CMD = sys.argv[2]
TIMEOUT = float(os.environ.get("TIMEOUT", "1800"))
TERMS = ["Segmentation fault", "ZM_GECKO_STALL_END", "ZM_PNG_DONE", "ZM_REG_DONE"]

qargs = ["qemu-system-x86_64",
         "-cpu", "Nehalem,-vme,+pdpe1gb,-xsave,-xsaveopt,-xsavec,-fsgsbase,-invpcid,+syscall,+lm,enforce",
         "-smp", "1", "-display", "none", "-vga", "none", "-no-reboot",
         "-serial", "pty", "-monitor", "none", "-m", "size=3G",
         "-netdev", "user,id=net0", "-device", "virtio-net-pci,netdev=net0,id=net0",
         "-kernel", KERNEL, "-initrd", INITRD,
         "-drive", f"file={DISK},if=none,id=ffdisk,format=raw,readonly=on",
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

def pump(timeout, patterns, label=""):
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
        for pat in patterns:
            if pat in txt:
                print(f"[driver] {label}: found {pat!r} at {time.time():.0f}", flush=True)
                return pat
        if proc.poll() is not None: break
    print(f"[driver] {label}: timeout waiting {patterns!r}", flush=True); return None

def send(s):
    print(">>>", s[:200] + (" ..." if len(s) > 200 else ""), flush=True)
    os.write(fd, (s + "\n").encode())

pump(60, ["/ #"], "boot-prompt")
buf = b""
send(CMD)
t0 = time.time()
pat = pump(TIMEOUT, TERMS, "firefox")
print(f"[driver] elapsed {time.time()-t0:.0f}s terminal={pat!r}", flush=True)
time.sleep(2.0)   # let the dispatcher finish the census lines after the crash
r, _, _ = select.select([fd], [], [], 2.0)
if fd in r:
    try:
        data = os.read(fd, 65536)
        if data: out.write(data); out.flush()
    except OSError:
        pass
proc.kill(); proc.wait()
print("log", OUTLOG, os.path.getsize(OUTLOG), flush=True)
