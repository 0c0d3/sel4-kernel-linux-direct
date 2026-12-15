#!/usr/bin/env python3
"""Drive QEMU guest serial via -serial pty, send shell commands, capture log."""
import os, re, select, subprocess, sys, time

KERNEL = "/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99"
INITRD = "/tmp/opencode/sel4-direct3/dispatcher/out/root-task.elf"
OUTLOG = sys.argv[1] if len(sys.argv) > 1 else "/tmp/opencode/sel4-direct3/dispatcher/out/boot88-pty.log"
CMDS = ["hello", "uname -a", "id", "pwd", "ls /", "ls /bin", "cat /etc/os-release",
        "echo hola", "clear", "exit"]

proc = subprocess.Popen([
    "qemu-system-x86_64",
    "-cpu", "Nehalem,-vme,+pdpe1gb,-xsave,-xsaveopt,-xsavec,-fsgsbase,-invpcid,+syscall,+lm,enforce",
    "-smp", "1", "-display", "none", "-serial", "pty", "-monitor", "none",
    "-m", "size=3G", "-kernel", KERNEL, "-initrd", INITRD,
], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)

pts_path = None
deadline = time.time() + 15
# stderr is a pipe; QEMU prints the pty path there early. Read with select.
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
print("stderr:", errbuf.decode(errors="ignore")[:2000])
if not pts_path:
    print("FATAL: no pts path; proc poll=", proc.poll())
    proc.kill(); sys.exit(2)
print("guest serial pts:", pts_path)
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

pump(14)  # boot to shell prompt; shell must survive idle at prompt
for i, cmd in enumerate(CMDS):
    print(f">>> sending: {cmd}")
    os.write(fd, (cmd + "\n").encode())
    pump(2.5 if i < len(CMDS)-1 else 8)  # after exit: allow init respawn
print(">>> sending: echo back-from-respawn (respawned shell check)")
os.write(fd, b"echo back-from-respawn\n")
pump(4)
print(">>> sending: exit (respawned shell)")
os.write(fd, b"exit\n")
pump(4)
out.close()
os.close(fd)
try:
    proc.terminate()
    proc.wait(timeout=5)
except Exception:
    proc.kill()
print("done, log:", OUTLOG, "size:", os.path.getsize(OUTLOG))
