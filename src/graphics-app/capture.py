#!/usr/bin/env python3
"""
capture.py -- drive QEMU, take real guest screendumps, inject keys, build PNG/GIF.

Modes:
  linux   boot host bzImage + F6 rootfs (test harness), wait for GFXAPP_READY,
          screendump -> sendkey arrows/space/q/r -> screendumps, PNG + GIF.
  sel4    boot the pristine sel4test par (first-build kernel + re-packed
          driver image from TAREA B2/C2) with -device virtio-gpu-pci,
          screendump whatever the guest shows (cycle-1 evidence: no gfx
          app is spawned there, F2 dispatcher does not exist yet).

The QEMU monitor is driven over a unix socket (HMP: screendump/sendkey).
PPM -> PNG/GIF conversion is done with PIL (no ffmpeg on this host).

Examples:
  python3 capture.py --mode linux --device virtio-gpu \
      --kernel /boot/vmlinuz-6.14.0-37-generic \
      --initrd /tmp/opencode/sel4-direct4/graphics/out/rootfs.cpio.gz \
      --outdir /tmp/opencode/sel4-direct4/graphics/captures/cycleN
  python3 capture.py --mode sel4 --device virtio-gpu \
      --kernel .../kernel-x86_64-pc99 --initrd .../sel4-ubuntu-boot.img \
      --outdir .../captures/cycle1-sel4
"""
import argparse, json, os, socket, subprocess, sys, time

CPU = ("Nehalem,-vme,+pdpe1gb,-xsave,-xsaveopt,-xsavec,"
       "-fsgsbase,-invpcid,+syscall,+lm,enforce")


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
    import statistics
    im = Image.open(ppm_path).convert("RGB")
    small = im.resize((64, 48))
    px = list(small.getdata())
    mean = tuple(sum(c[i] for c in px) / len(px) for i in range(3))
    nonblack = sum(1 for p in px if sum(p) > 30) / len(px) * 100.0
    return {"size": im.size, "mean_rgb": [round(m, 1) for m in mean],
            "nonblack_pct_64x48": round(nonblack, 1)}


def diff_pct(a_path, b_path):
    from PIL import Image
    a = Image.open(a_path).convert("RGB").resize((128, 96))
    b = Image.open(b_path).convert("RGB").resize((128, 96))
    pa, pb = list(a.getdata()), list(b.getdata())
    diff = sum(1 for x, y in zip(pa, pb) if abs(x[0]-y[0]) + abs(x[1]-y[1]) + abs(x[2]-y[2]) > 30)
    return round(diff / len(pa) * 100.0, 1)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--mode", choices=["linux", "sel4"], default="linux")
    ap.add_argument("--device", choices=["virtio-gpu", "vga"], default="virtio-gpu")
    ap.add_argument("--kernel", required=True)
    ap.add_argument("--initrd", required=True)
    ap.add_argument("--outdir", required=True)
    ap.add_argument("--boot-timeout", type=int, default=90)
    ap.add_argument("--gif-out", default=None,
                    help="final GIF path (default: <outdir>/gfx-app-demo.gif)")
    args = ap.parse_args()

    os.makedirs(args.outdir, exist_ok=True)
    serial = os.path.join(args.outdir, "serial.log")
    mon_path = os.path.join(args.outdir, "monitor.sock")
    capinfo = os.path.join(args.outdir, "capture-info.txt")

    # virtio-gpu: drop the default VGA so the virtio scanout becomes
    # console 0 (plain `screendump` otherwise captures the VGA fbcon,
    # 720x400 -- cycle-2 bug). Also name it gpu0 for device screendumps.
    dev_args = (["-vga", "none", "-device", "virtio-gpu-pci,id=gpu0"]
                if args.device == "virtio-gpu"
                else ["-vga", "std"])
    if args.mode == "linux":
        append = "console=tty0 console=ttyS0 panic=-1 loglevel=7"
        cmd = ["qemu-system-x86_64", "-cpu", CPU, "-smp", "1", "-m", "1024",
               "-display", "none", "-serial", f"file:{serial}",
               "-monitor", f"unix:{mon_path},server,nowait",
               "-no-reboot", *dev_args,
               "-kernel", args.kernel, "-initrd", args.initrd,
               "-append", append]
    else:
        cmd = ["qemu-system-x86_64", "-cpu", CPU, "-smp", "1", "-m", "3072",
               "-display", "none", "-serial", f"file:{serial}",
               "-monitor", f"unix:{mon_path},server,nowait",
               "-no-reboot", *dev_args,
               "-kernel", args.kernel, "-initrd", args.initrd]

    info = {"mode": args.mode, "device": args.device, "qemu_cmd": " ".join(cmd),
            "frames": {}}
    print("+", " ".join(cmd), flush=True)
    proc = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    lines = []
    def log(s):
        print(s, flush=True); lines.append(s)

    frames_ppm = []
    try:
        # wait for monitor socket
        for _ in range(100):
            if os.path.exists(mon_path):
                break
            time.sleep(0.2)
        mon = Monitor(mon_path)
        log(f"monitor connected, banner ok")

        def snap(name):
            ppm = os.path.join(args.outdir, name + ".ppm")
            if args.device == "virtio-gpu":
                mon.cmd(f"screendump {ppm} gpu0")
                time.sleep(0.4)
                if not (os.path.exists(ppm) and os.path.getsize(ppm) > 0):
                    mon.cmd(f"screendump {ppm}")
                    time.sleep(0.4)
            else:
                mon.cmd(f"screendump {ppm}")
                time.sleep(0.4)
            exists = os.path.exists(ppm) and os.path.getsize(ppm) > 0
            log(f"screendump {name}: exists={exists} size={os.path.getsize(ppm) if exists else 0}")
            if exists:
                frames_ppm.append((name, ppm))
                info["frames"][name] = frame_stats(ppm)
            return ppm

        def key(k, pause=0.25):
            out = mon.cmd(f"sendkey {k}")
            log(f"sendkey {k}: sent")
            time.sleep(pause)

        if args.mode == "sel4":
            ok = wait_marker(serial, "All is well in the universe", args.boot_timeout)
            log(f"sel4 suite finished marker: {ok}")
            time.sleep(2)
            snap("sel4-virtio-gpu-screen")
        else:
            ok = wait_marker(serial, "GFXAPP_READY", args.boot_timeout)
            log(f"GFXAPP_READY seen: {ok}")
            if not ok:
                snap("frame-X-noready")
                raise SystemExit("guest never reported GFXAPP_READY; see serial.log")
            time.sleep(1.0)
            snap("frame-1-initial")
            time.sleep(1.2)                      # let counter advance
            for _ in range(3):
                key("right")
            for _ in range(2):
                key("down")
            time.sleep(0.6)
            snap("frame-2-moved")
            key("spc", 0.3)                      # pause counter
            time.sleep(1.0)
            snap("frame-3-paused")
            key("q", 0.3)                        # close window
            time.sleep(0.5)
            snap("frame-4-closed")
            key("r", 0.3)                        # reopen
            time.sleep(0.6)
            snap("frame-5-reopened")
        mon.cmd("quit")
        mon.close()
    finally:
        try:
            proc.wait(timeout=15)
        except subprocess.TimeoutExpired:
            proc.kill()
    log(f"qemu exit: {proc.returncode}")

    # ---- PNG + GIF via PIL -------------------------------------------------
    from PIL import Image
    png_paths = []
    for name, ppm in frames_ppm:
        png = os.path.join(args.outdir, name + ".png")
        Image.open(ppm).convert("RGB").save(png)
        png_paths.append(png)
        log(f"PNG {png} stats={info['frames'].get(name)}")
    # pairwise diffs (proof the screen actually changed)
    names = [n for n, _ in frames_ppm]
    for a, b in zip(names, names[1:]):
        d = diff_pct(os.path.join(args.outdir, a + ".ppm"),
                     os.path.join(args.outdir, b + ".ppm"))
        info[f"diff_{a}_vs_{b}_pct"] = d
        log(f"diff {a} -> {b}: {d}% pixels changed")

    gif_path = args.gif_out or os.path.join(args.outdir, "gfx-app-demo.gif")
    gif_frames = [n for n in names if n in
                  ("frame-1-initial", "frame-2-moved", "frame-4-closed", "frame-5-reopened")]
    if not gif_frames:
        gif_frames = names
    if gif_frames:
        imgs = []
        for n in gif_frames:
            im = Image.open(os.path.join(args.outdir, n + ".png")).convert("RGB")
            w, h = im.size
            scale = min(1.0, 800.0 / w)
            if scale < 1.0:
                im = im.resize((int(w * scale), int(h * scale)))
            imgs.append(im)
        imgs[0].save(gif_path, save_all=True, append_images=imgs[1:],
                     duration=500, loop=0)
        info["gif"] = gif_path
        info["gif_frames"] = gif_frames
        log(f"GIF {gif_path} frames={gif_frames}")

    with open(capinfo, "w") as f:
        f.write("capture.py output\n")
        f.write("\n".join(lines) + "\n\n")
        f.write(json.dumps(info, indent=2) + "\n")
    print(f"wrote {capinfo}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
