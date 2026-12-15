#!/usr/bin/env python3
"""Boot the seL4 root task with the Firefox image, send one guest command and
capture the serial log while the host Marionette client drives Firefox.

Same QEMU/PTY plumbing as run_gecko.py (ff-untyped), plus:
  - CLIENT: shell command of the host-side Marionette client; it is started
    right after the guest command is sent and the boot ends when it exits.
  - the serial log keeps being pumped for GRACE seconds after the client.
Env: KERNEL, INITRD, TIMEOUT, DISK, CLIENT, CLIENT_TIMEOUT, GRACE.
"""
import fcntl
import os
import re
import select
import subprocess
import sys
import time

KERNEL = os.environ.get("KERNEL", "/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99")
INITRD = os.environ["INITRD"]
OUTLOG = sys.argv[1]
DISK = os.environ.get("DISK", "/tmp/opencode/sel4-direct7/ff-fs/work/img/firefox.img")
CMD = sys.argv[2]
TIMEOUT = float(os.environ.get("TIMEOUT", "1800"))
CLIENT = os.environ.get("CLIENT", "")
CLIENT_TIMEOUT = float(os.environ.get("CLIENT_TIMEOUT", str(TIMEOUT)))
GRACE = float(os.environ.get("GRACE", "20"))
# MOZ_CRASH is NOT terminal: a forked child can crash while the browser keeps
# running (seen in ff-untyped boot 9 too).  The boot ends when marclient exits
# (ZM_MARIONETTE_END printed by the shell) or on the driver timeout.
TERMS = ["Segmentation fault", "ZM_MARIONETTE_END"]

qargs = ["qemu-system-x86_64",
         "-cpu", "Nehalem,-vme,+pdpe1gb,-xsave,-xsaveopt,-xsavec,-fsgsbase,-invpcid,+syscall,+lm,enforce",
         "-smp", "1", "-display", "none", "-vga", "none", "-no-reboot",
         "-serial", "pty", "-monitor", "none", "-m", os.environ.get("MEM", "size=3G"),
         "-netdev", "user,id=net0", "-device", "virtio-net-pci,netdev=net0,id=net0",
         "-kernel", KERNEL, "-initrd", INITRD,
         "-drive", f"file={DISK},if=none,id=ffdisk,format=raw,readonly=on",
         "-device", "virtio-blk-pci,drive=ffdisk,disable-modern=on"]
proc = subprocess.Popen(qargs, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                        stderr=subprocess.PIPE, text=True)
pts = None
err = b""
deadline = time.time() + 20
fl = fcntl.fcntl(proc.stdout.fileno(), fcntl.F_GETFL)
fcntl.fcntl(proc.stdout.fileno(), fcntl.F_SETFL, fl | os.O_NONBLOCK)
while time.time() < deadline and not pts:
    try:
        d = os.read(proc.stdout.fileno(), 4096)
        if d:
            err += d
            mm = re.search(rb"(/dev/pts/\d+)", err)
            if mm:
                pts = mm.group(1).decode()
    except BlockingIOError:
        pass
    time.sleep(0.1)
print("pts", pts, err.decode(errors="ignore")[:300], flush=True)
if not pts:
    proc.kill()
    sys.exit(2)
fd = os.open(pts, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
out = open(OUTLOG, "wb")
buf = b""


def pump_serial(seconds, until=None):
    """Read serial for `seconds` or until `until()` is true; append to log."""
    global buf
    end = time.time() + seconds
    while time.time() < end:
        if until and until():
            return True
        r, _, _ = select.select([fd], [], [], 0.5)
        if fd in r:
            try:
                data = os.read(fd, 65536)
            except OSError:
                data = b""
            if data:
                out.write(data)
                out.flush()
                buf += data
                txt = buf.decode(errors="ignore")
                for pat in TERMS:
                    if pat in txt:
                        print(f"[driver] serial terminal marker {pat!r}", flush=True)
                        return True
        if proc.poll() is not None:
            return True
    return False


def send(s):
    print(">>>", s[:200] + (" ..." if len(s) > 200 else ""), flush=True)
    os.write(fd, (s + "\n").encode())


# Boot prompt
end = time.time() + 90
while time.time() < end:
    pump_serial(0.5)
    if b"/ #" in buf:
        break
buf = b""
send(CMD)
print("[driver] command sent", flush=True)
time.sleep(3)
pump_serial(5)

client = None
if CLIENT:
    env = dict(os.environ)
    client = subprocess.Popen(CLIENT, shell=True, env=env,
                              stdout=sys.stdout, stderr=subprocess.STDOUT)
    print(f"[driver] client pid {client.pid}", flush=True)

t0 = time.time()
marker = False
if client is not None:
    while time.time() - t0 < CLIENT_TIMEOUT:
        marker = pump_serial(1.0)
        if marker:
            break
        if client.poll() is not None:
            print(f"[driver] client exited rc={client.returncode}", flush=True)
            break
    if client.poll() is None:
        client.kill()
        print("[driver] client killed after CLIENT_TIMEOUT", flush=True)
else:
    marker = pump_serial(TIMEOUT)

# Always drain GRACE seconds after the terminal marker: crash reports and the
# dispatcher census are printed right after the first MOZ_CRASH line.
pump_serial(GRACE)

print(f"[driver] elapsed {time.time() - t0:.0f}s marker={marker}", flush=True)
proc.kill()
proc.wait()
out.close()
print("log", OUTLOG, os.path.getsize(OUTLOG), flush=True)
