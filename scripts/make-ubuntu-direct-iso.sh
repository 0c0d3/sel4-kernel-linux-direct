#!/usr/bin/env bash
# make-ubuntu-direct-iso.sh - userspace x86_64 estatico tipo Ubuntu directo
# (clase BusyBox/minimo propio) para correr sobre seL4+personality o como
# initramfs de un kernel Linux en VM (fase de prueba del subagente C).
#
# NO es guest/VMM ni imagen ARM: arma /init + /bin/* estaticos, los empaqueta
# en rootfs.cpio.gz (= initrd.img) y, si hay kernel + isolinux/grub locales,
# produce una ISO booteable con xorriso/genisoimage. Sin sudo, sin instalar
# paquetes. Re-ejecutable: borra y recrea solo sus directorios de trabajo.
#
# Uso:
#   scripts/make-ubuntu-direct-iso.sh [--workdir DIR] [--out DIR]
#                                     [--kernel PATH|--kernel none]
#                                     [--skip-iso]
# Env: UBUNTU_DIRECT_WORKDIR, UBUNTU_DIRECT_OUT, KERNEL
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
SRC_DIR="$PROJECT_DIR/src/ubuntu-userland/src"
MANIFEST_DST_DIR="$PROJECT_DIR/src/ubuntu-userland"

WORKDIR="${UBUNTU_DIRECT_WORKDIR:-/tmp/opencode/sel4-direct/userspace}"
OUT_DIR="${UBUNTU_DIRECT_OUT:-}"
KERNEL_OPT=""
SKIP_ISO=0

usage() {
    sed -n '2,20p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
}

while [ $# -gt 0 ]; do
    case "$1" in
        --workdir) WORKDIR="$2"; shift 2 ;;
        --workdir=*) WORKDIR="${1#*=}"; shift ;;
        --out) OUT_DIR="$2"; shift 2 ;;
        --out=*) OUT_DIR="${1#*=}"; shift ;;
        --kernel) KERNEL_OPT="$2"; shift 2 ;;
        --kernel=*) KERNEL_OPT="${1#*=}"; shift ;;
        --skip-iso) SKIP_ISO=1; shift ;;
        -h|--help) usage; exit 0 ;;
        *) echo "unknown arg: $1" >&2; usage >&2; exit 2 ;;
    esac
done
[ -n "$OUT_DIR" ] || OUT_DIR="$WORKDIR/out"

# --- safety: only ever delete inside the chosen workdir ---------------------
case "$WORKDIR" in
    /|"$PROJECT_DIR"|"") echo "refusing unsafe WORKDIR: $WORKDIR" >&2; exit 1 ;;
esac
mkdir -p "$WORKDIR" "$OUT_DIR" || {
    WORKDIR="$(mktemp -d "${TMPDIR:-/tmp}/ubuntu-direct.XXXXXX")"
    OUT_DIR="$WORKDIR/out"; mkdir -p "$OUT_DIR"
    echo "WARN: fallback WORKDIR=$WORKDIR" >&2
}

BUILD_DIR="$WORKDIR/build"
ROOTFS="$WORKDIR/rootfs"
STAGE="$WORKDIR/iso-staging"
CPIO="$WORKDIR/rootfs.cpio"
CPIO_GZ="$OUT_DIR/rootfs.cpio.gz"
INITRD="$OUT_DIR/initrd.img"
ISO="$OUT_DIR/ubuntu-direct.iso"
MANIFEST="$OUT_DIR/manifest.txt"

log() { printf '== %s\n' "$*"; }
warn() { printf 'WARN: %s\n' "$*" >&2; }

# --- tool inventory (no installs) -------------------------------------------
log "checking local tools"
for t in gcc gzip python3; do
    command -v "$t" >/dev/null 2>&1 || { echo "missing required tool: $t" >&2; exit 1; }
done
BUSYBOX_BIN=""
if command -v busybox >/dev/null 2>&1; then
    if file "$(command -v busybox)" 2>/dev/null | grep -q 'statically linked'; then
        BUSYBOX_BIN="$(command -v busybox)"
    else
        warn "busybox at $(command -v busybox) is not static; using own programs only"
    fi
fi
ISO_TOOL=""
command -v xorriso >/dev/null 2>&1 && ISO_TOOL=xorriso
[ -z "$ISO_TOOL" ] && command -v genisoimage >/dev/null 2>&1 && ISO_TOOL=genisoimage
ISOLINUX_BIN=""; LDLINUX_C32=""
for d in /usr/lib/ISOLINUX /usr/lib/syslinux /usr/share/syslinux; do
    [ -f "$d/isolinux.bin" ] && ISOLINUX_BIN="$d/isolinux.bin"
done
for d in /usr/lib/syslinux/modules/bios /usr/lib/syslinux; do
    [ -f "$d/ldlinux.c32" ] && LDLINUX_C32="$d/ldlinux.c32"
done
GRUB_MKRESCUE=""
command -v grub-mkrescue >/dev/null 2>&1 && GRUB_MKRESCUE="$(command -v grub-mkrescue)"
printf 'busybox(static)=%s iso_tool=%s isolinux=%s ldlinux=%s grub-mkrescue=%s\n' \
    "${BUSYBOX_BIN:-none}" "${ISO_TOOL:-none}" "${ISOLINUX_BIN:-none}" \
    "${LDLINUX_C32:-none}" "${GRUB_MKRESCUE:-none}"

# --- kernel autodetect --------------------------------------------------------
KERNEL_SRC=""
if [ -n "$KERNEL_OPT" ]; then
    KERNEL_SRC="$KERNEL_OPT"
elif [ -n "${KERNEL:-}" ]; then
    KERNEL_SRC="$KERNEL"
else
    for cand in /boot/vmlinuz-6.14.0-37-generic /boot/vmlinuz /boot/vmlinuz-*; do
        if [ -r "$cand" ] && [ -f "$cand" ]; then KERNEL_SRC="$cand"; break; fi
    done
fi
if [ "$KERNEL_SRC" = "none" ]; then KERNEL_SRC=""; fi
if [ -n "$KERNEL_SRC" ] && [ ! -r "$KERNEL_SRC" ]; then
    warn "kernel '$KERNEL_SRC' not readable; building data-only ISO / cpio"
    KERNEL_SRC=""
fi
printf 'kernel=%s\n' "${KERNEL_SRC:-none}"

# --- compile own static programs ---------------------------------------------
log "compiling static programs from $SRC_DIR"
rm -rf "$BUILD_DIR"; mkdir -p "$BUILD_DIR"
for prog in hello uname sh init; do
    [ -f "$SRC_DIR/$prog.c" ] || { echo "missing source: $SRC_DIR/$prog.c" >&2; exit 1; }
done
gcc -static -Os -Wall -Wextra -o "$BUILD_DIR/hello"  "$SRC_DIR/hello.c"
gcc -static -Os -Wall -Wextra -o "$BUILD_DIR/uname"  "$SRC_DIR/uname.c"
gcc -static -Os -Wall -Wextra -o "$BUILD_DIR/minish" "$SRC_DIR/sh.c"
gcc -static -Os -Wall -Wextra -o "$BUILD_DIR/init"   "$SRC_DIR/init.c"
for f in "$BUILD_DIR"/*; do
    strip "$f" 2>/dev/null || true
    if ! file "$f" | grep -q 'statically linked'; then
        echo "ERROR: $f is not statically linked:" >&2; file "$f" >&2; exit 1
    fi
done

# --- assemble rootfs ----------------------------------------------------------
log "assembling rootfs at $ROOTFS"
rm -rf "$ROOTFS"
mkdir -p "$ROOTFS"/bin "$ROOTFS"/sbin "$ROOTFS"/usr/bin "$ROOTFS"/proc \
         "$ROOTFS"/sys "$ROOTFS"/dev "$ROOTFS"/tmp "$ROOTFS"/root \
         "$ROOTFS"/mnt "$ROOTFS"/etc "$ROOTFS"/etc/init.d
chmod 0755 "$ROOTFS" "$ROOTFS"/bin "$ROOTFS"/proc "$ROOTFS"/sys "$ROOTFS"/dev

install -m 0755 "$BUILD_DIR/init"   "$ROOTFS/init"
install -m 0755 "$BUILD_DIR/hello"  "$ROOTFS/bin/hello"
install -m 0755 "$BUILD_DIR/uname"  "$ROOTFS/bin/uname"
install -m 0755 "$BUILD_DIR/minish" "$ROOTFS/bin/minish"
ln -sf minish "$ROOTFS/bin/sh-own"

if [ -n "$BUSYBOX_BIN" ]; then
    install -m 0755 "$BUSYBOX_BIN" "$ROOTFS/bin/busybox"
    # applets as symlinks (skip our own init/uname; own files already win)
    for applet in $($ROOTFS/bin/busybox --list 2>/dev/null || busybox --list); do
        case "$applet" in init|linuxrc|uname) continue ;; esac
        [ -e "$ROOTFS/bin/$applet" ] || [ -L "$ROOTFS/bin/$applet" ] || \
            ln -sf busybox "$ROOTFS/bin/$applet"
    done
    ln -sf busybox "$ROOTFS/bin/sh"
else
    warn "no static busybox: /bin/sh -> minish (own shell)"
    ln -sf minish "$ROOTFS/bin/sh"
    for a in ls cat echo clear mount umount dmesg hostname whoami id pwd \
             cp mv rm mkdir touch ln chmod grep head tail wc sleep kill \
             true false test date find df ps; do
        [ -e "$ROOTFS/bin/$a" ] || ln -sf minish "$ROOTFS/bin/$a.noop"
    done
    rm -f "$ROOTFS"/bin/*.noop
fi

cat > "$ROOTFS/etc/os-release" <<'EOF'
NAME="Ubuntu Direct (static userspace)"
ID=ubuntu-direct
PRETTY_NAME="Ubuntu Direct static x86_64 (BusyBox + own programs)"
VERSION_ID="direct"
EOF
printf 'ubuntu-direct\n' > "$ROOTFS/etc/hostname"
cat > "$ROOTFS/etc/profile" <<'EOF'
export PATH=/bin:/sbin:/usr/bin:/usr/sbin
export HOME=/root
export TERM=linux
export PS1='ubuntu-direct:~# '
EOF
cat > "$ROOTFS/README.txt" <<'EOF'
ubuntu-direct rootfs (x86_64 static)
  /init           PID1: mounts /proc /sys /dev, execs /bin/sh (BusyBox) or /bin/minish
  /bin/busybox    static BusyBox applets (sh, ls, cat, mount, ...)
  /bin/hello      own static test program
  /bin/uname      own static uname(1)
  /bin/minish     own tiny shell: echo ls cat help clear uname hello pwd exit
Try:  hello ; uname -a ; echo hola ; ls / ; cat /etc/os-release ; clear
EOF
touch "$ROOTFS/dev/.keep"   # dev nodes are synthesized into the cpio (see gen_newc.py)

# --- pack cpio (newc, owner 0:0, synthesized /dev nodes) ----------------------
log "packing $CPIO_GZ"
cat > "$WORKDIR/gen_newc.py" <<'PYEOF'
import os, stat, sys
root, outpath = sys.argv[1], sys.argv[2]
entries = []  # (arcname, mode, data, rdevmaj, rdevmin)
def add(arc, full):
    st = os.lstat(full); mode = st.st_mode
    if stat.S_ISLNK(mode):
        entries.append((arc, mode, os.readlink(full).encode(), 0, 0))
    elif stat.S_ISDIR(mode):
        entries.append((arc, mode, b'', 0, 0))
    elif stat.S_ISREG(mode):
        with open(full, 'rb') as fh: entries.append((arc, mode, fh.read(), 0, 0))
    elif stat.S_ISCHR(mode) or stat.S_ISBLK(mode):
        entries.append((arc, mode, b'', os.major(st.st_rdev), os.minor(st.st_rdev)))
    else:
        entries.append((arc, mode, b'', 0, 0))
entries.append((".", stat.S_IFDIR | 0o755, b'', 0, 0))
for cur, dirs, files in os.walk(root):
    for name in dirs + files:
        full = os.path.join(cur, name)
        add("./" + os.path.relpath(full, root), full)
    dirs[:] = [d for d in dirs if not os.path.islink(os.path.join(cur, d))]
have = {e[0] for e in entries}
for arc, mode, maj, mnr in [
    ("./dev/console", stat.S_IFCHR | 0o600, 5, 1),
    ("./dev/null",    stat.S_IFCHR | 0o666, 1, 3),
    ("./dev/zero",    stat.S_IFCHR | 0o666, 1, 5),
    ("./dev/tty",     stat.S_IFCHR | 0o666, 5, 0),
    ("./dev/ttyS0",   stat.S_IFCHR | 0o600, 4, 64),
    ("./dev/ptmx",    stat.S_IFCHR | 0o666, 5, 2),
]:
    if arc not in have:
        entries.append((arc, mode, b'', maj, mnr))
entries.sort(key=lambda e: e[0])
ino = 1
with open(outpath, 'wb') as out:
    def emit(name, mode, data, rmaj, rmin):
        global ino
        hdr = ("070701%08X%08X%08X%08X%08X%08X%08X%08X%08X%08X%08X%08X%08X" %
               (ino, mode, 0, 0, 1, 0, len(data), 0, 0, rmaj, rmin, len(name) + 1, 0))
        ino += 1
        raw = hdr.encode() + name.encode() + b'\0'
        out.write(raw + b'\0' * ((4 - len(raw) % 4) % 4))
        out.write(data + b'\0' * ((4 - len(data) % 4) % 4))
    for arc, mode, data, rmaj, rmin in entries:
        emit(arc, mode, data, rmaj, rmin)
    emit("TRAILER!!!", 0, b'', 0, 0)
    pos = out.tell()
    out.write(b'\0' * ((512 - pos % 512) % 512))
PYEOF
python3 "$WORKDIR/gen_newc.py" "$ROOTFS" "$CPIO"
gzip -n -9 -c "$CPIO" > "$CPIO_GZ"
cp "$CPIO_GZ" "$INITRD"
log "cpio listing (first entries):"; cpio -it < "$CPIO" 2>/dev/null | head -20 || true

# --- ISO ----------------------------------------------------------------------
ISO_MODE="none"
if [ "$SKIP_ISO" -eq 0 ]; then
    log "building ISO staging at $STAGE"
    rm -rf "$STAGE"; mkdir -p "$STAGE/boot/isolinux"
    cat > "$STAGE/README.txt" <<'EOF'
Ubuntu Direct (static x86_64 userspace) - boot instructions
=============================================================
Option A (this ISO, BIOS/CD boot):
  qemu-system-x86_64 -cdrom ubuntu-direct.iso -boot d -m 512 \
      -display none -serial stdio
  (or with a display: drop -display/-serial; use console=tty0)
Option B (direct kernel, no bootloader):
  qemu-system-x86_64 -kernel boot/vmlinuz -initrd boot/initrd.img \
      -append "console=tty0 console=ttyS0" -m 512 -display none -serial stdio
  (console=ttyS0 last = preferred /dev/console; the ISO also has a
   linux-vga entry with the reverse order for graphical console use.)
  Extract vmlinuz/initrd.img from this ISO, or point -kernel at any
  x86_64 Linux bzImage (e.g. /boot/vmlinuz) and -initrd at initrd.img
  from the build output directory.
At the prompt try: hello ; uname -a ; ls / ; cat /etc/os-release ; clear
NOTE for seL4 path: on seL4+personality there is no Linux bzImage /
isolinux stage - feed rootfs.cpio.gz (initrd.img) directly as the
ramfs/initramfs image to the personality loader.
EOF
    cp "$CPIO_GZ" "$STAGE/boot/rootfs.cpio.gz"
    cp "$INITRD"  "$STAGE/boot/initrd.img"
    cp "$MANIFEST" "$STAGE/manifest.txt" 2>/dev/null || true

    if [ -n "$KERNEL_SRC" ] && [ -n "$ISOLINUX_BIN" ] && [ -n "$LDLINUX_C32" ] && [ -n "$ISO_TOOL" ]; then
        cp "$KERNEL_SRC" "$STAGE/boot/vmlinuz"
        cp "$ISOLINUX_BIN" "$STAGE/boot/isolinux/isolinux.bin"
        cp "$LDLINUX_C32" "$STAGE/boot/isolinux/ldlinux.c32"
        for m in menu.c32 libutil.c32 libcom32.c32; do
            src="/usr/lib/syslinux/modules/bios/$m"
            [ -f "$src" ] && cp "$src" "$STAGE/boot/isolinux/$m" || true
        done
        cat > "$STAGE/boot/isolinux/isolinux.cfg" <<'EOF'
DEFAULT linux-serial
PROMPT 0
TIMEOUT 30
LABEL linux-serial
  MENU LABEL Ubuntu Direct, serial console (default, ttyS0 preferred)
  KERNEL /boot/vmlinuz
  APPEND initrd=/boot/initrd.img console=tty0 console=ttyS0
LABEL linux-vga
  MENU LABEL Ubuntu Direct, VGA console (tty0 preferred)
  KERNEL /boot/vmlinuz
  APPEND initrd=/boot/initrd.img console=ttyS0 console=tty0
EOF
        if [ "$ISO_TOOL" = xorriso ]; then
            xorriso -as mkisofs -iso-level 3 -o "$ISO" -V UBUNTU_DIRECT -J -R \
                -b boot/isolinux/isolinux.bin -c boot/isolinux/boot.cat \
                -no-emul-boot -boot-load-size 4 -boot-info-table "$STAGE"
        else
            genisoimage -o "$ISO" -V UBUNTU_DIRECT -J -R -l \
                -b boot/isolinux/isolinux.bin -c boot/isolinux/boot.cat \
                -no-emul-boot -boot-load-size 4 -boot-info-table "$STAGE"
        fi
        ISO_MODE="isolinux-$ISO_TOOL"
    elif [ -n "$KERNEL_SRC" ] && [ -n "$GRUB_MKRESCUE" ]; then
        warn "isolinux not found; trying grub-mkrescue fallback (untested here)"
        cp "$KERNEL_SRC" "$STAGE/boot/vmlinuz"
        mkdir -p "$STAGE/boot/grub"
        cat > "$STAGE/boot/grub/grub.cfg" <<'EOF'
set timeout=3
set default=0
menuentry "Ubuntu Direct static userspace (serial)" {
  linux /boot/vmlinuz initrd=/boot/initrd.img console=tty0 console=ttyS0
}
menuentry "Ubuntu Direct static userspace (VGA)" {
  linux /boot/vmlinuz initrd=/boot/initrd.img console=ttyS0 console=tty0
}
EOF
        "$GRUB_MKRESCUE" -o "$ISO" "$STAGE"
        ISO_MODE="grub-mkrescue"
    else
        warn "no kernel and/or bootloader tool: building DATA ISO (cpio only)"
        if [ "$ISO_TOOL" = xorriso ]; then
            xorriso -as mkisofs -iso-level 3 -o "$ISO" -V UBUNTU_DIRECT -J -R "$STAGE"
            ISO_MODE="data-xorriso"
        elif [ -n "$ISO_TOOL" ]; then
            genisoimage -o "$ISO" -V UBUNTU_DIRECT -J -R -l "$STAGE"
            ISO_MODE="data-genisoimage"
        else
            warn "no xorriso/genisoimage: skipping ISO, cpio artifacts remain"
            ISO_MODE="none"
        fi
    fi
fi

# --- manifest ------------------------------------------------------------------
log "writing manifest"
{
    echo "ubuntu-direct manifest (generated by scripts/make-ubuntu-direct-iso.sh)"
    echo "date_utc=$(date -u +%Y-%m-%dT%H:%M:%SZ)"
    echo "host=$(uname -a)"
    echo "workdir=$WORKDIR"
    echo "kernel=${KERNEL_SRC:-none}"
    echo "iso_mode=$ISO_MODE"
    echo "busybox=${BUSYBOX_BIN:-none}"
    echo "gcc=$(gcc --version 2>/dev/null | head -1)"
    echo
    echo "== sources (sha256) =="
    (cd "$SRC_DIR" && sha256sum hello.c uname.c sh.c init.c) || true
    echo
    echo "== binaries =="
    for f in "$ROOTFS/init" "$ROOTFS/bin/busybox" "$ROOTFS/bin/hello" \
             "$ROOTFS/bin/uname" "$ROOTFS/bin/minish"; do
        [ -e "$f" ] || continue
        ls -l "$f"; file "$f"; sha256sum "$f"
    done
    echo
    echo "== rootfs tree =="
    (cd "$ROOTFS" && find . | sort)
    echo
    echo "== artifacts =="
    for f in "$CPIO_GZ" "$INITRD" "$ISO"; do
        [ -f "$f" ] || { echo "absent $f"; continue; }
        ls -l "$f"; sha256sum "$f"
    done
    echo
    echo "== boot (subagent C) =="
    echo "ISO : qemu-system-x86_64 -cdrom ubuntu-direct.iso -boot d -m 512 -display none -serial stdio"
    echo "direct: qemu-system-x86_64 -kernel <bzImage> -initrd initrd.img -append 'console=tty0 console=ttyS0' -m 512 -display none -serial stdio"
    echo "seL4/personality: feed rootfs.cpio.gz as ramfs/initramfs (no bzImage/isolinux stage)"
} > "$MANIFEST"
cp "$MANIFEST" "$STAGE/manifest.txt" 2>/dev/null || true

# deliverable copy into the project tree (manifest only; artifacts stay in workdir)
if mkdir -p "$MANIFEST_DST_DIR" 2>/dev/null; then
    cp "$MANIFEST" "$MANIFEST_DST_DIR/manifest.txt" && echo "copied manifest -> $MANIFEST_DST_DIR/manifest.txt"
else
    warn "cannot write manifest copy to $MANIFEST_DST_DIR"
fi

log "done"
ls -lh "$CPIO_GZ" "$INITRD" ${ISO:+} 2>/dev/null || true
[ -f "$ISO" ] && ls -lh "$ISO" || true
echo "ISO_MODE=$ISO_MODE"
echo "KERNEL_USED=${KERNEL_SRC:-none}"
echo "MANIFEST=$MANIFEST"
