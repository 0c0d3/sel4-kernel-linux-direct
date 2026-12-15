#!/bin/sh
# ff-shmcap final boot: regression gates + the Firefox screenshot workload.
# Terminal markers: ZM_PNG_DONE (full command completed) or Segmentation fault.
set -eu
SAND=/tmp/opencode/sel4-direct7/ff-shmcap
N=${1:-12}
LOG=$SAND/logs/shmcap-boot-$N.log
mkdir -p "$SAND/logs"
echo "START $(date +%s) $(date)" > "$LOG.time"
trap 'echo "END $(date +%s) $(date)" >> "$LOG.time"' EXIT
PREFS='printf "user_pref(\"network.dns.disableIPv6\", true);\nuser_pref(\"browser.shell.checkDefaultBrowser\", false);\nuser_pref(\"browser.aboutwelcome.enabled\", false);\nuser_pref(\"datareporting.policy.dataSubmissionEnabled\", false);\nuser_pref(\"toolkit.telemetry.enabled\", false);\nuser_pref(\"app.update.disabledForTesting\", true);\nuser_pref(\"browser.cache.disk.enable\", false);\nuser_pref(\"network.http.max-connections\", 1);\nuser_pref(\"network.captive-portal-service.enabled\", false);\nuser_pref(\"network.connectivity-service.enabled\", false);\n"'
CMD="hello_dyn; echo hello_rc_is_\$?; fsmap; /usr/lib/firefox/firefox-bin --version; mkdir -p /tmp/ffab; $PREFS > /tmp/ffab/user.js; HOME=/tmp DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent GSETTINGS_BACKEND=memory NO_AT_BRIDGE=1 GTK_A11Y=none MOZ_HEADLESS=1 MOZ_DISABLE_CONTENT_SANDBOX=1 MOZ_DISABLE_GPU_SANDBOX=1 MOZ_FORCE_DISABLE_E10S=1 MOZ_CRASHREPORTER_DISABLE=1 /usr/lib/firefox/firefox-bin --headless --no-remote --window-size 800,600 --profile /tmp/ffab --screenshot /tmp/ab.png about:blank; R=\$?; echo ff_rc_is_\$R; ls -l /tmp/ab.png; sha256sum /tmp/ab.png; base64 /tmp/ab.png; X=; echo ZM_PNG\${X}_DONE"
INITRD=$SAND/proj/out/root-task.elf TIMEOUT=${TIMEOUT:-1800} python3 $SAND/run_gecko.py "$LOG" "$CMD"
