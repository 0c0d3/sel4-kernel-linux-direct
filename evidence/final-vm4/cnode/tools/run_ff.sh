#!/bin/sh
# ff-cnode: boot the ff-cnode root-task with the Firefox image and run
# headless Firefox. Usage: ./run_ff.sh LOG [EXTRA_CMD...]
set -eu
SAND=/tmp/opencode/sel4-direct7/ff-cnode
LOG=${1:-$SAND/logs/cnode-boot-1.log}
shift || true
echo "START $(date +%s) $(date)" > "$LOG.time"
trap 'echo "END $(date +%s) $(date)" >> "$LOG.time"' EXIT
CMD='mkdir -p /tmp/ffprof /tmp/h; printf "user_pref(\"network.dns.disableIPv6\", true);\nuser_pref(\"browser.shell.checkDefaultBrowser\", false);\nuser_pref(\"browser.aboutwelcome.enabled\", false);\nuser_pref(\"datareporting.policy.dataSubmissionEnabled\", false);\nuser_pref(\"toolkit.telemetry.enabled\", false);\nuser_pref(\"app.update.disabledForTesting\", true);\nuser_pref(\"browser.cache.disk.enable\", false);\nuser_pref(\"network.http.max-connections\", 1);\n" > /tmp/ffprof/user.js; HOME=/tmp MOZ_HEADLESS=1 MOZ_DISABLE_CONTENT_SANDBOX=1 MOZ_DISABLE_GPU_SANDBOX=1 MOZ_FORCE_DISABLE_E10S=1 MOZ_CRASHREPORTER_DISABLE=1 /usr/lib/firefox/firefox-bin --headless --safe-mode --no-remote --profile /tmp/ffprof --window-size 800,600 --screenshot /tmp/lf.png http://10.0.2.2:18080/ ; echo ff-rc=$?; ls -l /tmp/lf.png; echo ls-done@@ls-done'
INITRD=$SAND/proj/out/root-task.elf TIMEOUT=${TIMEOUT:-1500} python3 $SAND/drive_page.py "$LOG" /tmp/opencode/sel4-direct7/ff-fs/work/img/firefox.img "$CMD" "$@"
