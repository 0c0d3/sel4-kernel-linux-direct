#!/usr/bin/env bash
# boot-vm.sh — harness QEMU reutilizable (TAREA C, sel4-kernel-linux-direct)
#
# Modos:
#   sel4   : -kernel <seL4-elf> -initrd <image>          (multiboot via QEMU, ej. sel4test/baseline)
#   linux  : -kernel <bzImage> -initrd <rootfs.cpio.gz> -append "console=ttyS0 ..."
#   iso    : -cdrom <iso> -boot d                        (Linux ISO El Torito / CD boot)
#   auto   : infiere por tipo de artefacto (default)
#
# Uso:
#   boot-vm.sh [--mode auto|sel4|linux|iso] [--kernel K] [--initrd I] [--iso ISO]
#              [--timeout SEC=75] [--mem MB=3072] [--log FILE] [--append STR]
#              [--cpu STR] [--input-file FILE] [--extra-qemu-args STR]
#
# Ejemplos:
#   boot-vm.sh --kernel ../sel4-linux-integration/first-build/kernel-x86_64-pc99 \
#              --initrd ../sel4-linux-integration/first-build/sel4test-driver-image-x86_64-pc99 \
#              --log qemu-boot-baseline.log
#   boot-vm.sh --kernel <bzImage> --initrd <rootfs.cpio.gz> --log qemu-boot.log \
#              --input-file cmds.txt        # se alimenta al sh tras unos segundos
#   boot-vm.sh --iso <ubuntu.iso> --log qemu-boot.log
#
# Notas: sin sudo. timeout(1) mata QEMU al vencer el plazo (exit 124 esperado
# si el guest queda idle en el prompt/sel4test). El log incluye header con el
# comando exacto. Si hay --input-file, un feeder en background escribe las
# lineas con pausa entre ellas para que un sh serial las reciba.
set -u
MODE=auto; KERNEL=""; INITRD=""; ISO=""; TIMEOUT=75; MEM=3072; LOG=""
APPEND="console=ttyS0,115200 panic=-1 quiet loglevel=7"
CPU="Nehalem,-vme,+pdpe1gb,-xsave,-xsaveopt,-xsavec,-fsgsbase,-invpcid,+syscall,+lm,enforce"
INPUT_FILE=""; EXTRA=""; INPUT_DELAY=12; SERIAL="mon:stdio"
while [ $# -gt 0 ]; do
  case "$1" in
    --mode) MODE="$2"; shift 2;;
    --kernel) KERNEL="$2"; shift 2;;
    --initrd) INITRD="$2"; shift 2;;
    --iso) ISO="$2"; shift 2;;
    --timeout) TIMEOUT="$2"; shift 2;;
    --mem) MEM="$2"; shift 2;;
    --log) LOG="$2"; shift 2;;
    --append) APPEND="$2"; shift 2;;
    --cpu) CPU="$2"; shift 2;;
    --input-file) INPUT_FILE="$2"; shift 2;;
    --input-delay) INPUT_DELAY="$2"; shift 2;;
    --serial) SERIAL="$2"; shift 2;;
    --extra-qemu-args) EXTRA="$2"; shift 2;;
    -h|--help) sed -n '2,30p' "$0"; exit 0;;
    *) echo "unknown arg: $1" >&2; exit 2;;
  esac
done
[ -n "$LOG" ] || LOG="qemu-boot.log"
command -v qemu-system-x86_64 >/dev/null || { echo "qemu-system-x86_64 missing" >&2; exit 2; }
command -v timeout >/dev/null || { echo "timeout(1) missing" >&2; exit 2; }
# --- infer mode ---
if [ "$MODE" = auto ]; then
  if [ -n "$ISO" ]; then MODE=iso;
  elif [ -n "$KERNEL" ]; then
    case "$KERNEL" in
      *bzImage*|*vmlinuz*|*linux*) MODE=linux;;
      *) MODE=sel4;;
    esac
  else echo "no --kernel/--iso given" >&2; exit 2; fi
fi
fail_check(){ [ -f "$1" ] || { echo "missing file: $1" >&2; exit 2; }; }
# QEMU (8.2) truncates -kernel/-initrd paths containing spaces
# ("Failed to open file '.../Proyecto'") even when argv is correctly quoted.
# Workaround: stage symlinks under a no-space dir and pass those to QEMU;
# the log header records both the original and staged paths.
STAGE_DIR=""; ORIG_KERNEL="$KERNEL"; ORIG_INITRD="$INITRD"; ORIG_ISO="$ISO"
cleanup_stage(){ [ -n "$STAGE_DIR" ] && rm -rf "$STAGE_DIR"; }
trap cleanup_stage EXIT
STAGED_RESULT=""
stage_one(){ # $1=orig $2=linkname -> sets STAGED_RESULT (orig if no space)
  case "$1" in
    *" "*) [ -z "$STAGE_DIR" ] && STAGE_DIR=$(mktemp -d /tmp/opencode/sel4-direct2/verify-boot/.qemu-stage.XXXXXX 2>/dev/null || mktemp -d)
           ln -s "$1" "$STAGE_DIR/$2"; STAGED_RESULT="$STAGE_DIR/$2";;
    *) STAGED_RESULT="$1";;
  esac
}
if [ "$SERIAL" = stdio ]; then
  # -nographic already claims stdio for the muxed serial+monitor; use explicit equivalents
  QARGS=(-cpu "$CPU" -smp 1 -display none -serial stdio -monitor none -m "size=${MEM}M" -no-reboot)
else
  QARGS=(-cpu "$CPU" -smp 1 -nographic -serial "$SERIAL" -m "size=${MEM}M" -no-reboot)
fi
case "$MODE" in
  sel4)
    fail_check "$KERNEL"; [ -n "$INITRD" ] && fail_check "$INITRD"
    stage_one "$KERNEL" kernel; KERNEL="$STAGED_RESULT"; stage_one "$INITRD" initrd; INITRD="$STAGED_RESULT"
    QARGS+=(-kernel "$KERNEL"); [ -n "$INITRD" ] && QARGS+=(-initrd "$INITRD")
    ;;
  linux)
    fail_check "$KERNEL"; [ -n "$INITRD" ] && fail_check "$INITRD"
    stage_one "$KERNEL" kernel; KERNEL="$STAGED_RESULT"; stage_one "$INITRD" initrd; INITRD="$STAGED_RESULT"
    QARGS+=(-kernel "$KERNEL" -append "$APPEND"); [ -n "$INITRD" ] && QARGS+=(-initrd "$INITRD")
    ;;
  iso)
    fail_check "$ISO"
    stage_one "$ISO" image.iso; ISO="$STAGED_RESULT"
    QARGS+=(-boot d -cdrom "$ISO")
    ;;
  *) echo "bad mode: $MODE" >&2; exit 2;;
esac
# shellcheck disable=SC2206
[ -n "$EXTRA" ] && QARGS+=($EXTRA)
CMD=(qemu-system-x86_64 "${QARGS[@]}")
{
  echo "== boot-vm.sh =="
  echo "date: $(date -Is 2>/dev/null || date)"
  echo "mode: $MODE  timeout: ${TIMEOUT}s  mem: ${MEM}M  cpu: $CPU"
  echo "kernel: ${ORIG_KERNEL:-<none>}  initrd: ${ORIG_INITRD:-<none>}  iso: ${ORIG_ISO:-<none>}"
  echo "staged (no-space) kernel: ${KERNEL:-<none>}  initrd: ${INITRD:-<none>}  iso: ${ISO:-<none>} stage_dir: ${STAGE_DIR:-<none>}"
  echo "append: $APPEND"
  echo "serial: $SERIAL (mon:stdio=tiene mux con monitor, stdin va al monitor salvo Ctrl-A c; stdio=stdin directo al guest)"
  echo "input_file: ${INPUT_FILE:-<none>}"
  printf 'cmd: timeout %s' "$TIMEOUT"; printf ' %q' "${CMD[@]}"; echo
  echo "--- qemu output follows ---"
} > "$LOG"
echo "boot-vm: mode=$MODE timeout=${TIMEOUT}s log=$LOG" >&2
echo "boot-vm: ${CMD[*]}" >&2
FEEDER=""
if [ -n "$INPUT_FILE" ]; then
  fail_check "$INPUT_FILE"
  FEEDER=$(mktemp /tmp/opencode/sel4-direct2/verify-boot/.feeder.XXXXXX.sh 2>/dev/null || mktemp)
  {
    echo '#!/usr/bin/env bash'
    echo "sleep $INPUT_DELAY"
    echo "while IFS= read -r line; do printf \"%s\\n\" \"\$line\"; sleep 2; done < $(printf %q "$INPUT_FILE")"
    fs=$(( TIMEOUT - INPUT_DELAY - 15 )); [ "$fs" -lt 5 ] && fs=5; echo "sleep $fs"
  } > "$FEEDER"; chmod +x "$FEEDER"
  "$FEEDER" | timeout --foreground "${TIMEOUT}s" "${CMD[@]}" >>"$LOG" 2>&1
  rc=${PIPESTATUS[1]:-0}
else
  timeout --foreground "${TIMEOUT}s" "${CMD[@]}" >>"$LOG" 2>&1 </dev/null
  rc=$?
fi
{
  echo "--- qemu exit ---"
  echo "exit_code: $rc (124 = timeout esperado si el guest quedo idle/prompt)"
  echo "end: $(date -Is 2>/dev/null || date)"
} >> "$LOG"
cat "$LOG" >&2
exit "$rc"
