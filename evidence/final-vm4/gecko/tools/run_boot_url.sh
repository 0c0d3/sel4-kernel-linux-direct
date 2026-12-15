#!/bin/sh
# ff-gecko boot 9: final validation of the delivered ELF.  Quick shell
# regression (hello_dyn) then a headless screenshot attempt of the local URL
# (host HTTP server on 10.0.2.2:18081).
set -eu
SAND=/tmp/opencode/sel4-direct7/ff-gecko
N=${1:-9}
LOG=$SAND/logs/gecko-boot-$N.log
echo "START $(date +%s) $(date)" > "$LOG.time"
trap 'echo "END $(date +%s) $(date)" >> "$LOG.time"' EXIT
PREFS='printf "user_pref(\"network.dns.disableIPv6\", true);\nuser_pref(\"browser.shell.checkDefaultBrowser\", false);\nuser_pref(\"browser.aboutwelcome.enabled\", false);\nuser_pref(\"datareporting.policy.dataSubmissionEnabled\", false);\nuser_pref(\"toolkit.telemetry.enabled\", false);\nuser_pref(\"app.update.disabledForTesting\", true);\nuser_pref(\"browser.cache.disk.enable\", false);\nuser_pref(\"network.http.max-connections\", 1);\nuser_pref(\"network.captive-portal-service.enabled\", false);\nuser_pref(\"network.connectivity-service.enabled\", false);\n"'
CMD="hello_dyn; H=\$?; echo hello_rc_is_\$H; mkdir -p /tmp/ffurl; $PREFS > /tmp/ffurl/user.js; HOME=/tmp DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent GSETTINGS_BACKEND=memory NO_AT_BRIDGE=1 GTK_A11Y=none MOZ_HEADLESS=1 MOZ_DISABLE_CONTENT_SANDBOX=1 MOZ_DISABLE_GPU_SANDBOX=1 MOZ_FORCE_DISABLE_E10S=1 MOZ_CRASHREPORTER_DISABLE=1 /usr/lib/firefox/firefox-bin --headless --no-remote --window-size 800,600 --profile /tmp/ffurl --screenshot /tmp/lf.png http://10.0.2.2:18081/; R=\$?; echo ff_rc_is_\$R; ls -l /tmp/lf.png; sha256sum /tmp/lf.png; base64 /tmp/lf.png; X=; echo ZM_PNG\${X}_DONE"
INITRD=$SAND/proj/out/root-task.elf TIMEOUT=${TIMEOUT:-1800} python3 $SAND/run_gecko.py "$LOG" "$CMD"
