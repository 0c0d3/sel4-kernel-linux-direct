#!/bin/sh
# ff-untyped boot: hidden-frame / screenshot config matrix (data: URL, no net).
#   B = e10s enabled (no MOZ_FORCE_DISABLE_E10S, processCount=2)  [first: most interesting]
#   A = the ff-connect config (MOZ_FORCE_DISABLE_E10S=1, processCount=1)
set -eu
SAND=/tmp/opencode/sel4-direct7/ff-untyped
N=${1:-5}
LOG=$SAND/logs/connect-boot-$N.log
mkdir -p "$SAND/logs"
echo "START $(date +%s) $(date)" > "$LOG.time"
trap 'echo "END $(date +%s) $(date)" >> "$LOG.time"' EXIT
PREFS='printf "user_pref(\"network.dns.disableIPv6\", true);\nuser_pref(\"browser.shell.checkDefaultBrowser\", false);\nuser_pref(\"browser.aboutwelcome.enabled\", false);\nuser_pref(\"datareporting.policy.dataSubmissionEnabled\", false);\nuser_pref(\"toolkit.telemetry.enabled\", false);\nuser_pref(\"app.update.disabledForTesting\", true);\nuser_pref(\"browser.cache.disk.enable\", false);\nuser_pref(\"browser.dom.window.dump.enabled\", true);\nuser_pref(\"dom.ipc.forkserver.enable\", true);\nuser_pref(\"fission.autostart\", false);\n"'
ENVBASE='HOME=/tmp DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent GSETTINGS_BACKEND=memory NO_AT_BRIDGE=1 GTK_A11Y=none MOZ_HEADLESS=1 MOZ_DISABLE_CONTENT_SANDBOX=1 MOZ_DISABLE_GPU_SANDBOX=1 MOZ_CRASHREPORTER_DISABLE=1'
FF='/usr/lib/firefox/firefox-bin --headless --no-remote --window-size 800,600'
CMD="rm -rf /tmp/ffa /tmp/ffb; mkdir -p /tmp/ffa /tmp/ffb; $PREFS > /tmp/ffa/user.js; printf 'user_pref(\"dom.ipc.processCount\", 2);\n' >> /tmp/ffa/user.js; cp /tmp/ffa/user.js /tmp/ffb/user.js; printf 'user_pref(\"dom.ipc.processCount\", 1);\n' >> /tmp/ffb/user.js
$ENVBASE $FF --profile /tmp/ffa --screenshot /tmp/b.png 'data:text/html,<h1>B</h1>'; echo CFG_B_rc=\$?; ls -l /tmp/b.png
$ENVBASE MOZ_FORCE_DISABLE_E10S=1 $FF --profile /tmp/ffb --screenshot /tmp/a.png 'data:text/html,<h1>A</h1>'; echo CFG_A_rc=\$?; ls -l /tmp/a.png
echo ZM_MATRIX_DONE"
INITRD=$SAND/proj/out/root-task.elf TIMEOUT=${TIMEOUT:-900} python3 $SAND/run_matrix.py "$LOG" "$CMD"
