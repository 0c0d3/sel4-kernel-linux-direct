#!/usr/bin/env bash
# make-sel4-boot-image.sh - imagen QEMU x86_64 seL4 pristino + personality
# sel4test con el guest de B1 REEMPAQUETADO en el formato real del loader.
#
# Hallazgo (verificado en ../sel4-linux-integration, NO inventado):
#   * El harness NO bootea una .iso ni un cpio.gz suelto. Bootea DOS archivos:
#       qemu-system-x86_64 -kernel <kernel-x86_64-pc99> \
#                          -initrd <sel4test-driver-image-x86_64-pc99>
#     (first-build/scripts/run-qemu.sh, first-build/MANIFEST.txt).
#   * El "initrd" es un ELF64 (sel4test-driver, root task) con una seccion
#     ._archive_cpio que contiene un CPIO newc SIN comprimir; el driver lee
#     _cpio_archive/_cpio_archive_end y busca hijos por nombre
#     (cpio_get_file). Hoy el unico entry es "sel4test-tests".
#   * El proceso de tests NO ve ese CPIO: define _cpio_archive[1] dummy
#     (src/tests/exec_personality.c:26-34). Por eso el unico loader de un
#     ELF ajeno que existe en el proyecto hermano embebe el guest como
#     array unsigned char[] en un header (exec_payload.h / patron
#     linux_guest_image.h de src/sel4test-linux-personality/CMakeLists.txt)
#     y lo carga con elf_newFile()+sel4utils_elf_load() en un VSpace nuevo.
#     Ese payload habla ABI seL4 (Send al endpoint), NO ABI Linux.
#   * El loader Linux M0 que citan README/STATUS (src/personality/
#     elf_load.*, src/runtime/guest_process.c, syscall dispatch) NO esta
#     en el arbol (find/grep en todo sel4-linux-integration: sin hits en
#     codigo). Sin ese dispatcher, un ELF Linux/glibc como /init de B1
#     no puede ejecutar: sus syscall (mount/fork/execve/uname/write...)
#     no tienen quien las sirva.
#
# Adaptacion que hace ESTE script (sin tocar el proyecto hermano):
#   1. Desempaqueta rootfs.cpio.gz de B1 y extrae /init (ELF64 ET_EXEC
#      estatico, sin PT_INTERP, entry < 2^32: cumple elf_load).
#   2. Genera ubuntu_guest_payload.h con /init embebido en el formato
#      exacto de exec_payload.h (LEN/ENTRY + array) para el loader
#      copiado en src/ubuntu-userland/personality/.
#   3. Reempaqueta el CPIO embebido en la SECCION ._archive_cpio del
#      driver prebuilt: stripea el entry "sel4test-tests" (3.09 MB ->
#      ~1.32 MB, mismos PT_LOAD/entry) y agrega el entry "init" (B1),
#      sin cambiar tamanio de seccion ni VAs del ELF (mismo layout).
#      Resultado: out/sel4-ubuntu-boot.img = imagen driver reempaquetada
#      (el -initrd del harness) cuyo CPIO contiene tests + guest "init"
#      localizable por cpio_get_file desde el proceso DRIVER.
#   4. Copia el kernel seL4 PRISTINO a out/kernel-x86_64-pc99.
#   El driver prebuilt sigue corriendo la suite sel4test (no spawnea
#   "init": eso requiere recompilar sel4test con el loader copiado +
#   dispatcher Linux, ver --rebuild-with-workspace y el BLOQUEO en
#   MANIFEST.txt). No se finge booteo de la shell Ubuntu en seL4.
#
# Uso:
#   scripts/make-sel4-boot-image.sh [opciones]
#     --kernel PATH            kernel seL4 pristino (default: autodetect)
#     --driver-image PATH      sel4test-driver-image (default: first-build)
#     --rootfs PATH            rootfs.cpio.gz de B1 (default: autodetect)
#     --workdir DIR            sandbox (default /tmp/opencode/sel4-direct2/userspace-iso)
#     --out DIR                salida (default $WORKDIR/out)
#     --rebuild-with-workspace DIR   EXPERIMENTAL/no ejercitado: copia el
#                              loader adaptado a un workspace sel4test y
#                              recompila. Requiere workspace ya sincronizado.
#     --boot-smoke             boot QEMU <75s, log a $WORKDIR/boot-smoke.log
#     --boot-timeout SEC       default 75
#   Env: SEL4_KERNEL, SEL4_DRIVER_IMAGE, UBUNTU_ROOTFS, SEL4_BOOT_WORKDIR,
#        SEL4_BOOT_OUT, SEL4TEST_WORKDIR
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
SIBLING_DIR="$(cd "$PROJECT_DIR/.." && pwd)/sel4-linux-integration"
USERLAND_DIR="$PROJECT_DIR/src/ubuntu-userland"

WORKDIR="${SEL4_BOOT_WORKDIR:-/tmp/opencode/sel4-direct2/userspace-iso}"
OUT_DIR="${SEL4_BOOT_OUT:-}"
KERNEL_OPT="${SEL4_KERNEL:-}"
DRIVER_OPT="${SEL4_DRIVER_IMAGE:-}"
ROOTFS_OPT="${UBUNTU_ROOTFS:-}"
WORKSPACE_OPT="${SEL4TEST_WORKDIR:-}"
REBUILD=0; BOOT_SMOKE=0; BOOT_TIMEOUT=75

usage() { sed -n '2,52p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; }
while [ $# -gt 0 ]; do
  case "$1" in
    --kernel) KERNEL_OPT="$2"; shift 2 ;;
    --kernel=*) KERNEL_OPT="${1#*=}"; shift ;;
    --driver-image) DRIVER_OPT="$2"; shift 2 ;;
    --driver-image=*) DRIVER_OPT="${1#*=}"; shift ;;
    --rootfs) ROOTFS_OPT="$2"; shift 2 ;;
    --rootfs=*) ROOTFS_OPT="${1#*=}"; shift ;;
    --workdir) WORKDIR="$2"; shift 2 ;;
    --workdir=*) WORKDIR="${1#*=}"; shift ;;
    --out) OUT_DIR="$2"; shift 2 ;;
    --out=*) OUT_DIR="${1#*=}"; shift ;;
    --rebuild-with-workspace) WORKSPACE_OPT="$2"; REBUILD=1; shift 2 ;;
    --rebuild-with-workspace=*) WORKSPACE_OPT="${1#*=}"; REBUILD=1; shift ;;
    --boot-smoke) BOOT_SMOKE=1; shift ;;
    --boot-timeout) BOOT_TIMEOUT="$2"; shift 2 ;;
    --boot-timeout=*) BOOT_TIMEOUT="${1#*=}"; shift ;;
    -h|--help) usage; exit 0 ;;
    *) echo "unknown arg: $1" >&2; usage >&2; exit 2 ;;
  esac
done
[ -n "$OUT_DIR" ] || OUT_DIR="$WORKDIR/out"
case "$WORKDIR" in /|"$PROJECT_DIR"|"") echo "refusing unsafe WORKDIR: $WORKDIR" >&2; exit 1 ;; esac
mkdir -p "$WORKDIR/work" "$WORKDIR/guest" "$OUT_DIR"

log() { printf '== %s\n' "$*"; }
warn() { printf 'WARN: %s\n' "$*" >&2; }
die() { echo "ERROR: $*" >&2; exit 1; }

for t in python3 strip gzip sha256sum file; do
  command -v "$t" >/dev/null 2>&1 || die "missing required tool: $t (sin sudo/instalacion: usar host existente)"
done

# --- autodetect (kernel pristino, driver y rootfs B1) ------------------------
# Default = par MATCHEADO de first-build: su kernel es ELF32 multiboot pc99,
# unico que QEMU -kernel acepta para este harness. El build-off de A1
# (/tmp/.../build-off/kernel.elf) existe pero es ELF64 y QEMU lo rechaza
# ("Cannot load x86-64 image, give a 32bit one", verificado en B2); queda
# como opcion explicita via --kernel, con ese bloqueo documentado.
[ -n "$KERNEL_OPT" ] || KERNEL_OPT="$SIBLING_DIR/first-build/kernel-x86_64-pc99"
[ -f "$KERNEL_OPT" ] || KERNEL_OPT="/tmp/opencode/sel4-direct/kernel/work-src/build-off/kernel.elf"
[ -n "$DRIVER_OPT" ] || DRIVER_OPT="$SIBLING_DIR/first-build/sel4test-driver-image-x86_64-pc99"
[ -n "$ROOTFS_OPT" ] || ROOTFS_OPT="/tmp/opencode/sel4-direct/userspace/out/rootfs.cpio.gz"
for f in "$KERNEL_OPT" "$DRIVER_OPT" "$ROOTFS_OPT"; do
  [ -r "$f" ] || die "input not readable: $f (pasar --kernel/--driver-image/--rootfs)"
done
printf 'kernel=%s\ndriver_image=%s\nrootfs=%s\nworkdir=%s\nout=%s\n' \
  "$KERNEL_OPT" "$DRIVER_OPT" "$ROOTFS_OPT" "$WORKDIR" "$OUT_DIR"
file "$KERNEL_OPT" "$DRIVER_OPT" "$ROOTFS_OPT"

GEN_HDR="$OUT_DIR/ubuntu_guest_payload.h"
IMG_OUT="$OUT_DIR/sel4-ubuntu-boot.img"
KRN_OUT="$OUT_DIR/kernel-x86_64-pc99"
MANIFEST="$OUT_DIR/MANIFEST.txt"
PY="$WORKDIR/work/repack.py"

# --- python: extraer guest del cpio B1, generar header, reempaquetar -------
cat > "$PY" <<'PYEOF'
import gzip, struct, sys, os
rootfs_gz, driver_in, driver_out, guest_dir, hdr_out, strip_note = sys.argv[1:7]

def parse_newc(buf):
    """Yield (name, mode, data) incl. trailer; buf sin comprimir."""
    pos = 0
    while pos + 110 <= len(buf):
        h = buf[pos:pos+110]
        if h[:6] not in (b'070701', b'070702'): pos += 4; continue
        f = lambda a,b: int(h[a:b],16)
        mode, filesize, namesize = f(14,22), f(54,62), f(94,102)
        name = buf[pos+110:pos+110+namesize-1].decode()
        dpos = (pos+110+namesize+3) & ~3
        data = buf[dpos:dpos+filesize]
        yield name, mode, data
        pos = (dpos+filesize+3) & ~3
        if name == 'TRAILER!!!': break

def emit_newc(entries):
    """entries: list[(name,mode,data)] -> bytes cpio newc con trailer."""
    out = bytearray(); ino = 1
    def emit(name, mode, data):
        nonlocal ino
        namesz = len(name)+1
        hdr = ("070701%08X%08X%08X%08X%08X%08X%08X%08X%08X%08X%08X%08X%08X" %
               (ino, mode, 0, 0, 1, 0, len(data), 0, 0, 0, 0, namesz, 0))
        ino += 1
        raw = hdr.encode() + name.encode() + b'\0'
        out.extend(raw + b'\0'*((4-len(raw)%4)%4))
        out.extend(data + b'\0'*((4-len(data)%4)%4))
    for n,m,d in entries: emit(n,m,d)
    emit("TRAILER!!!", 0, b'')
    return bytes(out)

# 1) guest de B1
rootfs = gzip.open(rootfs_gz,'rb').read()
want = {'./init':'init', './bin/hello':'hello', './bin/uname':'uname',
        './bin/minish':'minish', './bin/busybox':'busybox'}
found = {}
for name, mode, data in parse_newc(rootfs):
    if name in want and (mode & 0o170000) == 0o100000:
        found[want[name]] = (mode, data)
        p = os.path.join(guest_dir, want[name])
        open(p,'wb').write(data); os.chmod(p, 0o755)
if 'init' not in found: sys.exit("ERROR: ./init no encontrado en rootfs %s" % rootfs_gz)
listing = []
for name, mode, data in parse_newc(rootfs):
    listing.append("%s mode=%o size=%d" % (name, mode, len(data)))

# validar ELF del guest: ELF64 ET_EXEC x86-64, sin PT_INTERP, entry<2^32
def elf_info(d, label):
    if d[:4] != b'\x7fELF' or d[4] != 2: sys.exit("%s: no es ELF64" % label)
    etype, machine = struct.unpack_from('<HH', d, 16)
    entry, phoff = struct.unpack_from('<QQ', d, 24)
    phentsize, phnum = struct.unpack_from('<HH', d, 54)
    interp = False
    for i in range(phnum):
        ptype = struct.unpack_from('<I', d, phoff+i*phentsize)[0]
        if ptype == 3: interp = True
    print("%s: type=%d machine=%d entry=0x%x interp=%s" % (label, etype, machine, entry, interp))
    if etype != 2 or machine != 0x3e or interp or entry >= 1<<32:
        sys.exit("%s: incompatible con sel4utils_elf_load (ET_EXEC x86_64, no INTERP, entry<2^32)" % label)
    return entry

init_data = found['init'][1]
entry = elf_info(init_data, 'guest init')

# 2) header embebido (formato exec_payload.h)
with open(hdr_out, 'w') as fh:
    fh.write("/* Generated by scripts/make-sel4-boot-image.sh from B1 guest /init (%d bytes) -- do not edit. */\n" % len(init_data))
    fh.write("#pragma once\n\n")
    fh.write("#define UBUNTU_GUEST_PAYLOAD_LEN %d\n" % len(init_data))
    fh.write("#define UBUNTU_GUEST_ENTRY 0x%x\n\n" % entry)
    fh.write("static const unsigned char ubuntu_guest_payload[] = {\n")
    for i in range(0, len(init_data), 12):
        fh.write("    " + ", ".join("0x%02x" % b for b in init_data[i:i+12]) + ",\n")
    fh.write("};\n")

# 3) reempaquetar seccion ._archive_cpio del driver (sin mover VAs)
drv = bytearray(open(driver_in,'rb').read())
if drv[:4] != b'\x7fELF' or drv[4] != 2: sys.exit("driver no es ELF64")
shoff, = struct.unpack_from('<Q', drv, 0x28)
shentsize, shnum, shstrndx = struct.unpack_from('<HHH', drv, 0x3a)
secs = []
for i in range(shnum):
    o = shoff+i*shentsize
    nm,off,sz = struct.unpack_from('<I', drv, o)[0], struct.unpack_from('<Q', drv, o+24)[0], struct.unpack_from('<Q', drv, o+32)[0]
    secs.append((nm,off,sz))
str_off, str_sz = secs[shstrndx][1], secs[shstrndx][2]
strtab = bytes(drv[str_off:str_off+str_sz])
def secname(nm):
    e = strtab.find(b'\0', nm); return strtab[nm:e].decode()
arc = [s for s in secs if secname(s[0]) == '._archive_cpio']
if not arc: sys.exit("driver sin seccion ._archive_cpio")
_, arc_off, arc_size = arc[0]
old_entries = [(n,m,d) for n,m,d in parse_newc(bytes(drv[arc_off:arc_off+arc_size])) if n != 'TRAILER!!!']
print("cpio driver original: " + ", ".join("%s(%d)" % (n,len(d)) for n,m,d in old_entries))
tests = [(m,d) for n,m,d in old_entries if n == 'sel4test-tests']
if not tests: sys.exit('driver sin entry sel4test-tests en su CPIO')
orig_tests = tests[0][1]
stripped_path = strip_note
stripped = open(stripped_path,'rb').read()
elf_info(stripped, 'sel4test-tests stripped')
if struct.unpack_from('<Q', stripped, 24)[0] != struct.unpack_from('<Q', orig_tests, 24)[0]:
    sys.exit("entry stripped difiere del original")
new_arc = emit_newc([('sel4test-tests', tests[0][0], stripped),
                     ('init', 0o100755, init_data)])
print("cpio nuevo: sel4test-tests(%d) + init(%d) = %d bytes; seccion=%d" %
      (len(stripped), len(init_data), len(new_arc), arc_size))
if len(new_arc) > arc_size:
    sys.exit("BLOQUEO exacto: cpio nuevo (%d) no entra en seccion (%d) sin desplazar VAs" %
             (len(new_arc), arc_size))
new_arc += b'\0' * (arc_size - len(new_arc))
drv[arc_off:arc_off+arc_size] = new_arc
open(driver_out,'wb').write(bytes(drv))
open(os.path.join(guest_dir,'rootfs-listing.txt'),'w').write("\n".join(listing)+"\n")
PYEOF

# extraer tests original del CPIO embebido para stripearlo (mismo layout)
log "extracting sel4test-tests entry from driver CPIO section"
python3 - "$DRIVER_OPT" "$WORKDIR/work/tests.orig" <<'PYEOF'
import struct, sys
d = open(sys.argv[1],'rb').read()
shoff, = struct.unpack_from('<Q', d, 0x28)
shentsize, shnum, shstrndx = struct.unpack_from('<HHH', d, 0x3a)
secs = [(struct.unpack_from('<I',d,shoff+i*shentsize)[0],
         struct.unpack_from('<Q',d,shoff+i*shentsize+24)[0],
         struct.unpack_from('<Q',d,shoff+i*shentsize+32)[0]) for i in range(shnum)]
st = d[secs[shstrndx][1]:secs[shstrndx][1]+secs[shstrndx][2]]
name = lambda nm: st[nm:st.find(b'\0',nm)].decode()
off,sz = [(o,s) for n,o,s in secs if name(n)== '._archive_cpio'][0]
buf = d[off:off+sz]; pos = 0
while True:
    h = buf[pos:pos+110]; f = lambda a,b: int(h[a:b],16)
    nm = buf[pos+110:pos+110+f(94,102)-1].decode()
    dp = (pos+110+f(94,102)+3) & ~3
    if nm == 'sel4test-tests':
        open(sys.argv[2],'wb').write(buf[dp:dp+f(54,62)]); break
    pos = (dp+f(54,62)+3) & ~3
print("sel4test-tests extracted")
PYEOF
cp "$WORKDIR/work/tests.orig" "$WORKDIR/work/tests.stripped"
strip "$WORKDIR/work/tests.stripped" || die "strip fallo sobre sel4test-tests"
ls -l "$WORKDIR/work/tests.orig" "$WORKDIR/work/tests.stripped"

log "unpacking guest, generating embedded header, repacking driver CPIO section"
rm -f "$WORKDIR"/guest/*
python3 "$PY" "$ROOTFS_OPT" "$DRIVER_OPT" "$IMG_OUT" "$WORKDIR/guest" "$GEN_HDR" "$WORKDIR/work/tests.stripped"
cp "$KERNEL_OPT" "$KRN_OUT"; chmod +x "$KRN_OUT" "$IMG_OUT" || true

# --- rebuild opcional con workspace sel4test (EXPERIMENTAL, no ejercitado) --
if [ "$REBUILD" -eq 1 ]; then
  log "rebuild-with-workspace (experimental): $WORKSPACE_OPT"
  T="$WORKSPACE_OPT/projects/sel4test/apps/sel4test-tests/src/tests"
  [ -d "$T" ] || die "workspace sin $T (sincronizar sel4test antes; ver install-tests.sh del hermano)"
  warn "NO ejercitado en la corrida B2 (sin workspace en el host): este camino es el patron de install-tests.sh"
  mkdir -p "$WORKDIR/work/ws-copy"
  cp "$GEN_HDR" "$WORKDIR/work/ws-copy/ubuntu_guest_payload.h"
  cp "$USERLAND_DIR/personality/ubuntu_exec_personality.c" "$T"/ 2>/dev/null || \
    warn "falta personality/ubuntu_exec_personality.c en el proyecto (copia sandbox)"
  cp "$WORKDIR/work/ws-copy/ubuntu_guest_payload.h" "$T"/ || true
  ( cd "$WORKSPACE_OPT/build" && cmake . >/dev/null && ninja ) || \
    warn "rebuild fallo: queda la imagen reempaquetada por seccion (modo default)"
  for cand in "$WORKSPACE_OPT/build/images/sel4test-driver-image-x86_64-pc99"; do
    [ -f "$cand" ] && cp "$cand" "$IMG_OUT" && echo "rebuilt driver image -> $IMG_OUT"
  done
fi

# --- manifest ---------------------------------------------------------------
log "writing MANIFEST.txt"
{
  echo "sel4 boot image manifest (generated by scripts/make-sel4-boot-image.sh)"
  echo "date_utc=$(date -u +%Y-%m-%dT%H:%M:%SZ)"
  echo "host=$(uname -a)"
  echo "workdir=$WORKDIR"
  echo "kernel_src=$KERNEL_OPT"
  echo "driver_src=$DRIVER_OPT"
  echo "rootfs_src=$ROOTFS_OPT"
  echo "rebuild_workspace=${WORKSPACE_OPT:-none} rebuild=$REBUILD"
  echo
  echo "== formato real del harness (verificado en el codigo, no asumido) =="
  echo "boot: qemu -kernel <kernel> -initrd <driver-image> (DOS archivos, sin .iso)"
  echo "kernel default: first-build ELF32 pc99 (pareja del driver). El build-off"
  echo "  ELF64 de A1 es rechazado por QEMU -kernel pc99: 'Cannot load x86-64"
  echo "  image, give a 32bit one' (verificado B2, log en sandbox work/)."
  echo "initrd: ELF64 root task con seccion ._archive_cpio (cpio newc sin comprimir,"
  echo "        entries por nombre via cpio_get_file; hoy: sel4test-tests)"
  echo "tests: _cpio_archive dummy -> guest ajeno SOLO embebido como unsigned char[]"
  echo "       (exec_payload.h / linux_guest_image.h) + elf_newFile/sel4utils_elf_load"
  cat <<'EOF'
  loader Linux M0 (elf_load/guest_process/syscall dispatch) citado en
  sel4-linux-integration/README+STATUS.md: AUSENTE del arbol (find/grep).
  El payload de exec habla ABI seL4, no ABI Linux.

== adaptacion aplicada ==
1. /init de B1 extraido del rootfs.cpio.gz (estatico, ET_EXEC, sin PT_INTERP)
2. header embebido ubuntu_guest_payload.h (mismo formato que exec_payload.h)
3. seccion ._archive_cpio reempaquetada EN EL MISMO ELF: entry
   "sel4test-tests" stripeado + entry "init"; tamanio/VAs de seccion intactos
EOF
  echo
  echo "== inputs =="
  for f in "$KERNEL_OPT" "$DRIVER_OPT" "$ROOTFS_OPT" "$WORKDIR/work/tests.orig" "$WORKDIR/work/tests.stripped"; do
    [ -f "$f" ] || continue; ls -l "$f"; file "$f"; sha256sum "$f"
  done
  echo
  echo "== guest extraido de B1 =="
  for f in "$WORKDIR"/guest/*; do [ -f "$f" ] || continue; ls -l "$f"; file "$f" 2>/dev/null | head -1; sha256sum "$f"; done
  echo
  echo "== outputs =="
  for f in "$IMG_OUT" "$KRN_OUT" "$GEN_HDR"; do
    [ -f "$f" ] || { echo "absent $f"; continue; }; ls -l "$f"; file "$f"; sha256sum "$f"
  done
  echo
  echo "== QEMU (sanity; el boot formal completo lo hace el subagente C) =="
  echo "qemu-system-x86_64 -cpu Nehalem,-vme,+pdpe1gb,-xsave,-xsaveopt,-xsavec,-fsgsbase,-invpcid,+syscall,+lm,enforce -smp 1 -nographic -serial mon:stdio -m size=3G -kernel $KRN_OUT -initrd $IMG_OUT"
  echo
  echo "== BLOQUEO exacto para ejecutar la shell Ubuntu en seL4 =="
  cat <<'EOF'
  El driver prebuilt reempaquetado contiene el guest "init" en su CPIO y
  arranca la suite sel4test, pero NINGUN codigo en el arbol hermano:
  (a) spawnea "init" por nombre desde el driver, ni
  (b) implementa un fault-endpoint dispatcher de syscalls Linux
      (write/read/brk/mmap/arch_prctl/uname/exit estan citados en
      README/STATUS, pero src/personality/*.c y src/runtime/ no existen;
      el unico loader real, exec_personality.c, carga un payload de ABI
      seL4 con placeholders parcheados, inaplicables a un ELF glibc).
  B1 /init usa ademas mount/fork/execve/waitpid/mknod: sin dispatcher,
  ejecutarlo como guest seL4 faulta en el primer syscall Linux.
  Camino de desbloqueo (fuera del alcance acotado B2): recompilar sel4test
  en un workspace sel4test con la copia personality/ubuntu_exec_personality.c
  + ubuntu_guest_payload.h (ver --rebuild-with-workspace, no ejercitado:
  no hay workspace sel4test en el host) Y escribir el dispatcher Linux.
  Hasta entonces: imagen booteable = kernel pristino + driver reempaquetado
  (suite sel4test), guest presente como entry CPIO y como header embebido.
EOF
} > "$MANIFEST"

if mkdir -p "$USERLAND_DIR" 2>/dev/null; then
  cp "$MANIFEST" "$USERLAND_DIR/manifest-sel4-boot.txt" && echo "copied manifest -> $USERLAND_DIR/manifest-sel4-boot.txt"
else warn "cannot write manifest copy to $USERLAND_DIR"; fi

# --- boot smoke opcional -----------------------------------------------------
if [ "$BOOT_SMOKE" -eq 1 ]; then
  log "boot smoke (timeout ${BOOT_TIMEOUT}s) -> $WORKDIR/boot-smoke.log"
  command -v qemu-system-x86_64 >/dev/null 2>&1 || { warn "sin qemu-system-x86_64"; }
  if command -v qemu-system-x86_64 >/dev/null 2>&1; then
    set +e
    timeout "$BOOT_TIMEOUT" qemu-system-x86_64 \
      -cpu Nehalem,-vme,+pdpe1gb,-xsave,-xsaveopt,-xsavec,-fsgsbase,-invpcid,+syscall,+lm,enforce \
      -smp 1 -display none -monitor none -serial "file:$WORKDIR/boot-smoke.log" -m size=3G \
      -kernel "$KRN_OUT" -initrd "$IMG_OUT"
    echo "qemu exit=$? (124=timeout esperado si la suite no termino)"
    set -e
    grep -a -E 'Test suite passed|All is well|EXEC0001|tests passed' "$WORKDIR/boot-smoke.log" | head -5 || true
    wc -c "$WORKDIR/boot-smoke.log" || true
  fi
fi

log "done"
ls -lh "$IMG_OUT" "$KRN_OUT" "$GEN_HDR" "$MANIFEST"
echo "IMG_OUT=$IMG_OUT"
echo "KERNEL_OUT=$KRN_OUT"
echo "MANIFEST=$MANIFEST"
