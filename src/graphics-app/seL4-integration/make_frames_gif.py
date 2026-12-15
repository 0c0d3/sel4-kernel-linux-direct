#!/usr/bin/env python3
"""make_frames_gif.py -- assemble a short GIF from QEMU screendump PNGs.

The project's scripts/make-terminal-gif.py renders text logs; it cannot
consume PPM/PNG frames, so this standalone PIL script (no ffmpeg on the
host) does the frame assembly. capture.py also builds a GIF inline; this
script regenerates the final evidence GIF from the saved PNG frames so
the artifact is reproducible without re-booting:

  python3 make_frames_gif.py --in frame-1-initial-gpu0.png \
      --in frame-2-afterkeys-gpu0.png --out gfx-sel4-demo.gif \
      --max-width 800 --duration-ms 900

Frames wider than --max-width are downscaled preserving aspect.
"""
import argparse
from PIL import Image


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--in", dest="inputs", action="append", required=True,
                    help="input PNG/PPM frame (repeatable, in order)")
    ap.add_argument("--out", required=True)
    ap.add_argument("--max-width", type=int, default=800)
    ap.add_argument("--duration-ms", type=int, default=900)
    args = ap.parse_args()
    imgs = []
    for path in args.inputs:
        im = Image.open(path).convert("RGB")
        w, h = im.size
        if w > args.max_width:
            im = im.resize((args.max_width, int(h * args.max_width / w)))
        imgs.append(im)
        print(f"frame {path}: {im.size}")
    imgs[0].save(args.out, save_all=True, append_images=imgs[1:],
                 duration=args.duration_ms, loop=0)
    print(f"wrote {args.out} ({len(imgs)} frames x {args.duration_ms} ms)")


if __name__ == "__main__":
    main()
