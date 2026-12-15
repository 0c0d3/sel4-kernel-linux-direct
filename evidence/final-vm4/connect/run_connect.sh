#!/bin/sh
# ff-connect boot driver: regression gates + Firefox screenshot workload.
# Usage: ./run_connect.sh N   (N = boot number for log naming)
# The command is sent as THREE lines: busybox ash's line editor truncates a
# single line of ~1.2 kB and leaves an unbalanced quote in PS2 (reproduced on
# the host with the guest busybox).  Each line stays under ~900 bytes.
set -eu
SAND=/tmp/opencode/sel4-direct7/ff-connect
N=${1:-1}
LOG=$SAND/logs/connect-boot-$N.log
mkdir -p "$SAND/logs"
echo "START $(date +%s) $(date)" > "$LOG.time"
trap 'echo "END $(date +%s) $(date)" >> "$LOG.time"' EXIT
PREFS='printf "user_pref(\"network.dns.disableIPv6\", true);\nuser_pref(\"browser.shell.checkDefaultBrowser\", false);\nuser_pref(\"browser.aboutwelcome.enabled\", false);\nuser_pref(\"datareporting.policy.dataSubmissionEnabled\", false);\nuser_pref(\"toolkit.telemetry.enabled\", false);\nuser_pref(\"app.update.disabledForTesting\", true);\nuser_pref(\"browser.cache.disk.enable\", false);\nuser_pref(\"network.http.max-connections\", 1);\nuser_pref(\"network.captive-portal-service.enabled\", false);\nuser_pref(\"network.connectivity-service.enabled\", false);\nuser_pref(\"browser.dom.window.dump.enabled\", true);\nuser_pref(\"dom.ipc.processCount\", 1);\nuser_pref(\"fission.autostart\", false);\nuser_pref(\"dom.ipc.forkserver.enable\", false);\nuser_pref(\"extensions.webextensions.remote\", false);\n"'
MOZLOG='timestamp,sync,Process:5,nsDocShell:5,nsJar:5,Widget:5,nsHttp:4,nsSocketTransport:4,nsHostResolver:3'
CMD="hello_dyn; echo hello_rc_is_\$?; fsmap; /usr/lib/firefox/firefox-bin --version
mkdir -p /tmp/ffurl; $PREFS > /tmp/ffurl/user.js
export MOZ_LOG='$MOZLOG'; HOME=/tmp DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent GSETTINGS_BACKEND=memory NO_AT_BRIDGE=1 GTK_A11Y=none MOZ_HEADLESS=1 MOZ_DISABLE_CONTENT_SANDBOX=1 MOZ_DISABLE_GPU_SANDBOX=1 MOZ_FORCE_DISABLE_E10S=1 MOZ_CRASHREPORTER_DISABLE=1 /usr/lib/firefox/firefox-bin --headless --no-remote --window-size 800,600 --profile /tmp/ffurl --screenshot /tmp/lf.png http://10.0.2.2:18081/; R=\$?; echo ff_rc_is_\$R; ls -l /tmp/lf.png; sha256sum /tmp/lf.png; base64 /tmp/lf.png; X=; echo ZM_PNG\${X}_DONE"
INITRD=$SAND/proj/out/root-task.elf TIMEOUT=${TIMEOUT:-1800} python3 $SAND/run_gecko.py "$LOG" "$CMD"
