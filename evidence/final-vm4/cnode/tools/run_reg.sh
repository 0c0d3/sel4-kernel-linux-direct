#!/bin/sh
# ff-cnode: short regression boot on the same root-task (no Firefox load):
# hello_dyn (42), shm views (same + cross process), fsmap, firefox --version.
set -eu
SAND=/tmp/opencode/sel4-direct7/ff-cnode
LOG=${1:-$SAND/logs/cnode-reg-1.log}
echo "START $(date +%s) $(date)" > "$LOG.time"
trap 'echo "END $(date +%s) $(date)" >> "$LOG.time"' EXIT
INITRD=$SAND/proj/out/root-task.elf TIMEOUT=${TIMEOUT:-300} python3 $SAND/drive_page.py "$LOG" /tmp/opencode/sel4-direct7/ff-fs/work/img/firefox.img \
  'hello_dyn; echo status_hello=$?@@status_hello=' \
  'shmtest2@@m1 sees' \
  'shmtest3@@parent reads' \
  'fsmap@@FSMAP munmap' \
  '/usr/lib/firefox/firefox-bin --version@@Mozilla' \
  'echo REGDONE@@REGDONE'
