#!/usr/bin/env python3
"""W3 capture harness: boot seL4+F2(+gfx) in QEMU, screendump via monitor.

Usage:
  python3 capture.py --kernel KERNEL --initrd ROOT_TASK_ELF --outdir DIR \
      [--wait-ready MARKER] [--boot-timeout 90] [--device both|vga|virtio] \
      [--keys right,down,spc...] [--gif-out PATH]
Frames: frame-1-initial after ready marker, then after each key group.
For mode=probe just snapshot vga+gpu0 after a fixed wait.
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
            if not data: break
            self.buf += data
        out = self.buf.decode(errors="replace"); self.buf = b""
        return out
    def cmd(self, c):
        self.sock.sendall((c + "\n").encode())
        return self._read_prompt()
    def close(self):
        try: self.sock.close()
        except OSError: pass

def wait_marker(serial_path, marker, timeout):
    t0 = time.time()
    while time.time() - t0 < timeout:
        try:
            with open(serial_path, errors="replace") as f:
                if marker in f.read(): return True
        except FileNotFoundError: pass
        time.sleep(0.5)
    return False

def frame_stats(ppm_path):
    from PIL import Image
    im = Image.open(ppm_path).convert("RGB")
    small = im.resize((64, 48))
    px = list(small.getdata())
    mean = tuple(sum(c[i] for c in px) / len(px) for i in range(3))
    nonblack = sum(1 for p in px if sum(p) > 30) / len(px) * 100.0
    return {"size": im.size, "mean_rgb": [round(m,1) for m in mean],
            "nonblack_pct_64x48": round(nonblack,1)}

def diff_pct(a_path, b_path):
    from PIL import Image
    a = Image.open(a_path).convert("RGB").resize((128,96))
    b = Image.open(b_path).convert("RGB").resize((128,96))
    pa, pb = list(a.getdata()), list(b.getdata())
    d = sum(1 for x,y in zip(pa,pb) if abs(x[0]-y[0])+abs(x[1]-y[1])+abs(x[2]-y[2])>30)
    return round(d/len(pa)*100.0,1)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--kernel", required=True)
    ap.add_argument("--initrd", required=True)
    ap.add_argument("--outdir", required=True)
    ap.add_argument("--wait-ready", default="GFXAPP_READY")
    ap.add_argument("--boot-timeout", type=int, default=90)
    ap.add_argument("--probe-wait", type=int, default=0,
                    help="if >0, fixed wait seconds instead of marker (probe mode)")
    ap.add_argument("--device", choices=["both","vga","virtio"], default="both")
    ap.add_argument("--keys", default="right,right,right,down,down,spc,q,r",
                    help="comma list of QEMU sendkey names; frame per group")
    ap.add_argument("--gif-out", default=None)
    ap.add_argument("--ram-mb", default="3072")
    ap.add_argument("--extra-key-delay", type=float, default=0.6)
    args = ap.parse_args()
    os.makedirs(args.outdir, exist_ok=True)
    serial = os.path.join(args.outdir, "serial.log")
    mon_path = os.path.join(args.outdir, "monitor.sock")
    capinfo = os.path.join(args.outdir, "capture-info.txt")
    if args.device == "both":
        dev_args = ["-vga","std","-device","virtio-gpu-pci,id=gpu0"]
    elif args.device == "virtio":
        dev_args = ["-vga","none","-device","virtio-gpu-pci,id=gpu0"]
    else:
        dev_args = ["-vga","std"]
    cmd = ["qemu-system-x86_64","-cpu",CPU,"-smp","1","-m",args.ram_mb,
           "-display","none","-serial",f"file:{serial}",
           "-monitor",f"unix:{mon_path},server,nowait","-no-reboot",
           *dev_args,"-kernel",args.kernel,"-initrd",args.initrd]
    info = {"qemu_cmd":" ".join(cmd),"frames":{}}
    print("+"," ".join(cmd),flush=True)
    proc = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    lines = []
    def log(s):
        print(s,flush=True); lines.append(s)
    frames = []  # (name, ppm, target)
    try:
        for _ in range(100):
            if os.path.exists(mon_path): break
            time.sleep(0.2)
        mon = Monitor(mon_path)
        log("monitor connected")
        def snap(name, target=None):
            ppm = os.path.join(args.outdir, name + (f"-{target}" if target else "") + ".ppm")
            c = f"screendump {ppm}" + (f" {target}" if target else "")
            mon.cmd(c); time.sleep(0.5)
            exists = os.path.exists(ppm) and os.path.getsize(ppm)>0
            log(f"screendump {name} target={target}: exists={exists} size={os.path.getsize(ppm) if exists else 0}")
            if exists:
                frames.append((name,ppm,target))
                info["frames"][os.path.basename(ppm)] = frame_stats(ppm)
            return ppm
        def key(k, pause=0.3):
            mon.cmd(f"sendkey {k}"); log(f"sendkey {k}"); time.sleep(pause)
        if args.probe_wait:
            time.sleep(args.probe_wait)
            snap("probe-vga", None)
            if args.device=="both": snap("probe-gpu","gpu0")
            key("right",0.5)
            snap("probe-vga-afterkey",None)
        else:
            ok = wait_marker(serial, args.wait_ready, args.boot_timeout)
            log(f"ready marker {args.wait_ready!r}: {ok}")
            time.sleep(1.0)
            tgt = "gpu0" if args.device=="virtio" else None
            snap("frame-1-initial", tgt)
            time.sleep(1.2)
            keys = [k for k in args.keys.split(",") if k]
            # send in one burst, snapshot; then a second burst separated by pauses
            for k in keys: key(k,0.25)
            time.sleep(args.extra_key_delay)
            snap("frame-2-afterkeys", tgt)
            time.sleep(1.0)
            snap("frame-3-later", tgt)
            if tgt is None and args.device=="both":
                snap("frame-3-gpu0side","gpu0")
        mon.cmd("quit"); mon.close()
    finally:
        try: proc.wait(timeout=15)
        except subprocess.TimeoutExpired: proc.kill()
    log(f"qemu exit: {proc.returncode}")
    from PIL import Image
    for name,ppm,tgt in frames:
        png = ppm[:-4] + ".png"
        Image.open(ppm).convert("RGB").save(png)
        log(f"PNG {png} stats={info['frames'].get(os.path.basename(ppm))}")
    # diffs between consecutive default-target frames
    defs = [(n,p) for n,p,t in frames if t is None]
    for (na,pa),(nb,pb) in zip(defs,defs[1:]):
        d = diff_pct(pa,pb); info[f"diff_{na}_vs_{nb}_pct"]=d
        log(f"diff {na} -> {nb}: {d}%")
    gif_path = args.gif_out or os.path.join(args.outdir,"gfx-app-demo.gif")
    src = defs if defs else [(n,p) for n,p,t in frames]
    if src:
        imgs=[]
        for n,p in src:
            im = Image.open(p).convert("RGB")
            w,h = im.size
            scale = min(1.0, 800.0/w)
            if scale<1.0: im = im.resize((int(w*scale),int(h*scale)))
            imgs.append(im)
        imgs[0].save(gif_path, save_all=True, append_images=imgs[1:], duration=500, loop=0)
        info["gif"]=gif_path; info["gif_frames"]=[n for n,p in src]
        log(f"GIF {gif_path}")
    with open(capinfo,"w") as f:
        f.write("capture.py output\n"+"\n".join(lines)+"\n\n"+json.dumps(info,indent=2)+"\n")
    print(f"wrote {capinfo}")
    return 0

if __name__=="__main__":
    sys.exit(main())
