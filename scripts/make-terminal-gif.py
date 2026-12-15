#!/usr/bin/env python3
"""Convierte un log serial en un GIF animado de terminal (solo PIL).

Sin ffmpeg ni ImageMagick: usa PIL.Image para renderizar frames de
texto (verde/blanco sobre negro) y el encoder GIF de PIL.

Uso:
  python3 scripts/make-terminal-gif.py --input LOG --output GIF \
      --title "titulo" --tail 35
  python3 scripts/make-terminal-gif.py --input LOG --output GIF \
      --title "titulo" --lines 401:417

--lines es un rango 1-based inclusivo sobre el log crudo.
--tail toma las ultimas N lineas significativas (descarta al final las
lineas de harness de timeout de QEMU y blancos).

Limpia secuencias ANSI (p. ej. el ESC[6n que antepone BusyBox ash al
prompt), envuelve lineas largas, muestra la terminal de a una linea
por vez con ventana deslizante y, para lineas de prompt (`/ # cmd`),
un typing caracter a caracter por lotes. Este script NO afirma que el
log corrio sobre seL4: el titulo/caption lo decide quien lo invoca.
"""
import argparse
import re
import sys
import textwrap
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ANSI_RE = re.compile(r"\x1b\[[0-9;?]*[ -/]*[@-~]|\x1b\][^\x07]*(\x07|\x1b\\)|\x1b[()][0-9A-Z]")
CTRL_RE = re.compile(r"[\x00-\x08\x0b-\x1f\x7f]")
HARNESS_TAIL_RE = re.compile(
    r"^(qemu-system-x86_64: terminating|--- qemu exit|exit_code:|end:\s*\d{4}-)"
)
PROMPT_CMD_RE = re.compile(r"^/ #\s+\S")
HIGHLIGHT = ("Test suite passed", "All is well", "Run /init",
             "hello from", "ubuntu-direct init")

FONT_CANDIDATES = [
    "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
    "/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf",
]
FONT_BOLD_CANDIDATES = [
    "/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf",
    "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
]


def clean(line):
    line = ANSI_RE.sub("", line)
    line = CTRL_RE.sub("", line)
    return line.expandtabs(4).rstrip()


def load_font(candidates, size):
    for path in candidates:
        if Path(path).exists():
            return ImageFont.truetype(path, size)
    return ImageFont.load_default()


def select_lines(raw_lines, args):
    cleaned = [clean(l) for l in raw_lines]
    if args.lines:
        start_s, _, end_s = args.lines.partition(":")
        start, end = int(start_s), int(end_s)
        if start < 1 or end < start or end > len(cleaned):
            sys.exit(f"--lines fuera de rango: 1..{len(cleaned)}")
        selected = cleaned[start - 1:end]
        origin = f"lineas {start}:{end} de {args.input}"
    else:
        # descartar basura de harness solo al final del log
        while cleaned and (not cleaned[-1].strip() or HARNESS_TAIL_RE.match(cleaned[-1])):
            cleaned.pop()
        selected = cleaned[-args.tail:] if args.tail else cleaned
        while selected and not selected[-1].strip():
            selected.pop()
        origin = f"ultimas {len(selected)} lineas significativas (--tail {args.tail}) de {args.input}"
    return selected, origin


def wrap_lines(lines, cols):
    rows = []
    for line in lines:
        if not line:
            rows.append("")
        else:
            rows.extend(textwrap.wrap(
                line, width=cols, break_long_words=True,
                break_on_hyphens=False, replace_whitespace=False) or [""])
    return rows


def build_snapshots(rows):
    """Devuelve [(filas_visibles, duracion_ms), ...]."""
    snapshots = []
    for i, row in enumerate(rows):
        if PROMPT_CMD_RE.match(row):
            # typing: primero el prompt, despues el comando de a lotes
            cut = row.index(" ", 3) + 1
            lengths = list(range(cut, len(row) + 1, 3))
            if not lengths or lengths[-1] != len(row):
                lengths.append(len(row))
            for ln in lengths:
                snapshots.append((rows[:i] + [row[:ln]], 110))
        else:
            snapshots.append((rows[:i + 1], 480))
    if snapshots:
        vis, _ = snapshots[-1]
        snapshots[-1] = (vis, 2800)
    return snapshots


def render(snapshots, title, visible_rows, font_size, cols, save_dir=None):
    font = load_font(FONT_CANDIDATES, font_size)
    font_bold = load_font(FONT_BOLD_CANDIDATES, font_size)
    title_font = load_font(FONT_BOLD_CANDIDATES, max(12, font_size - 2))
    dummy = ImageDraw.Draw(Image.new("RGB", (8, 8)))
    char_w = dummy.textlength("M", font=font)
    line_h = int(font_size * 1.45)
    margin = 18
    header_h = 34
    width = int(margin * 2 + char_w * cols + 12)
    height = header_h + visible_rows * line_h + margin
    frames, durations = [], []
    green, white, yellow = (150, 255, 150), (240, 240, 240), (255, 235, 150)
    for idx, (rows, dur) in enumerate(snapshots):
        img = Image.new("RGB", (width, height), (0, 0, 0))
        d = ImageDraw.Draw(img)
        d.rectangle([0, 0, width, header_h], fill=(22, 22, 22))
        d.text((margin, 8), title, font=title_font, fill=white)
        visible = rows[-visible_rows:]
        y = header_h + 8
        for row in visible:
            if any(k in row for k in HIGHLIGHT):
                color, fnt = yellow, font_bold
            elif row.startswith("/ #"):
                color, fnt = white, font
            else:
                color, fnt = green, font
            d.text((margin, y), row, font=fnt, fill=color)
            y += line_h
        if visible:  # cursor de bloque tras la ultima linea
            cx = margin + dummy.textlength(visible[-1], font=font) + 2
            cy = header_h + 8 + (len(visible) - 1) * line_h
            d.rectangle([cx, cy, cx + int(char_w * 0.6), cy + font_size], fill=green)
        frames.append(img)
        durations.append(dur)
        if save_dir:
            img.save(Path(save_dir) / f"frame-{idx:04d}.png")
    return frames, durations


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--input", required=True, help="log serial de origen")
    ap.add_argument("--output", required=True, help="GIF de salida")
    ap.add_argument("--title", default="terminal", help="titulo en la barra superior")
    ap.add_argument("--tail", type=int, default=0, help="ultimas N lineas significativas")
    ap.add_argument("--lines", default="", help="rango 1-based inclusivo A:B")
    ap.add_argument("--cols", type=int, default=96)
    ap.add_argument("--rows-visible", type=int, default=20)
    ap.add_argument("--font-size", type=int, default=16)
    ap.add_argument("--save-frames", default="", help="dir opcional para guardar PNGs")
    args = ap.parse_args()
    if args.lines and args.tail:
        sys.exit("--lines y --tail son excluyentes")
    if not args.lines and not args.tail:
        args.tail = 35
    raw = Path(args.input).read_text(errors="replace").splitlines()
    lines, origin = select_lines(raw, args)
    if not lines:
        sys.exit("sin lineas seleccionadas")
    rows = wrap_lines(lines, args.cols)
    snapshots = build_snapshots(rows)
    save_dir = Path(args.save_frames) if args.save_frames else None
    if save_dir:
        save_dir.mkdir(parents=True, exist_ok=True)
    frames, durations = render(snapshots, args.title, args.rows_visible,
                               args.font_size, args.cols, save_dir)
    out = Path(args.output)
    out.parent.mkdir(parents=True, exist_ok=True)
    frames[0].save(out, save_all=True, append_images=frames[1:],
                   duration=durations, loop=0, optimize=True)
    print(f"origen: {origin}")
    print(f"lineas={len(lines)} filas={len(rows)} frames={len(frames)} -> {out} ({out.stat().st_size} bytes)")


if __name__ == "__main__":
    main()
