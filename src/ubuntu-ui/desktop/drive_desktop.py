#!/usr/bin/env python3
"""drive_desktop.py -- boot the ff-desktop image on pristine seL4 in QEMU.

QEMU: virtio-gpu-pci (framebuffer, -vga none) + legacy virtio-blk (FF-FS
disk with the GTK closure) + serial file + monitor socket for screendump.

Usage:
  python3 drive_desktop.py --kernel K --initrd root-task.elf --disk desktop.img \
      --outdir captures/cycleN [--wait-ready MARKER] [--boot-timeout 600]
      [--keys a,b] [--snapshot-wait 2]
"""
import argparse, json, os, socket, subprocess, sys, time

CPU = ("Nehalem,-vme,+pdpe1gb,-xsave,-xsaveopt,-xsavec,-fsgsbase,-invpcid,"
       "+syscall,+lm,enforce")


class Monitor:
    def __init__(self, path):
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.settimeout(10)
        self.sock.connect(path)
        self.buf = b""
        self._read_prompt()

    def _read_prompt(self):
        self.sock.settimeout(10)
        while b"(qemu)" not in self.buf:
            data = self.sock.recv(4096)
            if not data:
                break
            self.buf += data
        out = self.buf.decode(errors="replace")
        self.buf = b""
        return out

    def cmd(self, c):
        self.sock.sendall((c + "\n").encode())
        return self._read_prompt()

    def close(self):
        try:
            self.sock.close()
        except OSError:
            pass


def wait_marker(serial_path, marker, timeout):
    t0 = time.time()
    while time.time() - t0 < timeout:
        try:
            with open(serial_path, errors="replace") as f:
                if marker in f.read():
                    return True
        except FileNotFoundError:
            pass
        time.sleep(0.5)
    return False


def frame_stats(ppm_path):
    from PIL import Image
    im = Image.open(ppm_path).convert("RGB")
    small = im.resize((64, 48))
    px = list(small.getdata())
    mean = tuple(sum(c[i] for c in px) / len(px) for i in range(3))
    nonblack = sum(1 for p in px if sum(p) > 30) / len(px) * 100.0
    return {"size": im.size, "mean_rgb": [round(m, 1) for m in mean],
            "nonblack_pct_64x48": round(nonblack, 1)}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--kernel", required=True)
    ap.add_argument("--initrd", required=True)
    ap.add_argument("--disk", required=True)
    ap.add_argument("--outdir", required=True)
    ap.add_argument("--wait-ready", default="COMPOSITOR: presented")
    ap.add_argument("--boot-timeout", type=int, default=600)
    ap.add_argument("--keys", default="")
    ap.add_argument("--key-delay", type=float, default=0.3)
    ap.add_argument("--snapshot-wait", type=float, default=2.0)
    ap.add_argument("--extra-wait", type=float, default=5.0)
    ap.add_argument("--ram-mb", default="3072")
    args = ap.parse_args()
    os.makedirs(args.outdir, exist_ok=True)
    serial = os.path.join(args.outdir, "serial.log")
    mon_path = os.path.join(args.outdir, "monitor.sock")
    capinfo = os.path.join(args.outdir, "capture-info.txt")
    cmd = ["qemu-system-x86_64", "-cpu", CPU, "-smp", "1", "-m", args.ram_mb,
           "-display", "none", "-serial", f"file:{serial}",
           "-monitor", f"unix:{mon_path},server,nowait", "-no-reboot",
           "-vga", "none", "-device", "virtio-gpu-pci,id=gpu0",
           "-drive", f"file={args.disk},if=none,id=ffdisk,format=raw,readonly=on",
           "-device", "virtio-blk-pci,drive=ffdisk,disable-modern=on",
           "-kernel", args.kernel, "-initrd", args.initrd]
    info = {"qemu_cmd": " ".join(cmd), "frames": {}}
    print("+", " ".join(cmd), flush=True)
    proc = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    lines = []

    def log(s):
        print(s, flush=True)
        lines.append(s)

    frames = []
    try:
        for _ in range(100):
            if os.path.exists(mon_path):
                break
            time.sleep(0.2)
        mon = Monitor(mon_path)
        log("monitor connected")

        def snap(name):
            ppm = os.path.join(args.outdir, name + ".ppm")
            mon.cmd(f"screendump {ppm} gpu0")
            time.sleep(0.5)
            exists = os.path.exists(ppm) and os.path.getsize(ppm) > 0
            log(f"screendump {name}: exists={exists} size={os.path.getsize(ppm) if exists else 0}")
            if exists:
                frames.append((name, ppm))
                info["frames"][os.path.basename(ppm)] = frame_stats(ppm)

        if args.wait_ready:
            ok = wait_marker(serial, args.wait_ready, args.boot_timeout)
            log(f"ready marker {args.wait_ready!r}: {ok}")
        time.sleep(args.snapshot_wait)
        snap("frame-1-initial")
        if args.keys:
            for k in [k for k in args.keys.split(",") if k]:
                mon.cmd(f"sendkey {k}")
                log(f"sendkey {k}")
                time.sleep(args.key_delay)
            time.sleep(args.extra_wait)
            snap("frame-2-afterkeys")
        mon.cmd("quit")
        mon.close()
    finally:
        try:
            proc.wait(timeout=15)
        except subprocess.TimeoutExpired:
            proc.kill()
    log(f"qemu exit: {proc.returncode}")
    from PIL import Image
    for name, ppm in frames:
        png = ppm[:-4] + ".png"
        Image.open(ppm).convert("RGB").save(png)
        log(f"PNG {png} stats={info['frames'].get(os.path.basename(ppm))}")
    with open(capinfo, "w") as f:
        f.write("drive_desktop.py output\n" + "\n".join(lines) + "\n\n" + json.dumps(info, indent=2) + "\n")
    print(f"wrote {capinfo}")


if __name__ == "__main__":
    sys.exit(main())
