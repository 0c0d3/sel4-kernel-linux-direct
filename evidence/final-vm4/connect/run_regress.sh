#!/bin/sh
# ff-connect final regression boot: the three gates of the delivered ELF.
set -eu
SAND=/tmp/opencode/sel4-direct7/ff-connect
N=${1:-12}
LOG=$SAND/logs/regress-boot-$N.log
mkdir -p "$SAND/logs"
echo "START $(date +%s) $(date)" > "$LOG.time"
trap 'echo "END $(date +%s) $(date)" >> "$LOG.time"' EXIT
CMD="hello_dyn; echo hello_rc_is_\$?; fsmap; /usr/lib/firefox/firefox-bin --version; echo ZM_REG_DONE"
INITRD=$SAND/proj/out/root-task.elf TIMEOUT=${TIMEOUT:-900} python3 $SAND/run_fast.py "$LOG" "$CMD"
