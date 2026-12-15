#!/bin/sh
# ff-marionette boot driver: regression gates + headless Firefox with
# --marionette; the host client drives it (reverse tunnel, see
# marionette_client.py).
# Usage: ./run_marionette.sh N   (N = boot number for log naming)
# The command is sent as several lines: busybox ash's line editor truncates a
# single line of ~1.2 kB and leaves an unbalanced quote in PS2.  Each line
# stays under ~900 bytes.
set -eu
SAND=/tmp/opencode/sel4-direct7/ff-marionette
N=${1:-1}
LOG=$SAND/logs/marionette-boot-$N.log
CLOG=$SAND/logs/marionette-client-$N.log
mkdir -p "$SAND/logs" "$SAND/evidence"
echo "START $(date +%s) $(date)" > "$LOG.time"
trap 'echo "END $(date +%s) $(date)" >> "$LOG.time"' EXIT
PREFS='printf "user_pref(\"network.dns.disableIPv6\", true);\nuser_pref(\"browser.shell.checkDefaultBrowser\", false);\nuser_pref(\"browser.aboutwelcome.enabled\", false);\nuser_pref(\"datareporting.policy.dataSubmissionEnabled\", false);\nuser_pref(\"toolkit.telemetry.enabled\", false);\nuser_pref(\"app.update.disabledForTesting\", true);\nuser_pref(\"browser.cache.disk.enable\", false);\nuser_pref(\"network.captive-portal-service.enabled\", false);\nuser_pref(\"network.connectivity-service.enabled\", false);\nuser_pref(\"browser.dom.window.dump.enabled\", true);\nuser_pref(\"extensions.webextensions.remote\", false);\n" > /tmp/ffprof/user.js'
PREFS2='printf "user_pref(\"marionette.port\", 2828);\nuser_pref(\"dom.ipc.forkserver.enable\", true);\nuser_pref(\"toolkit.startup.max_resumed_crashes\", -1);\n" >> /tmp/ffprof/user.js'
PAGE='printf "<html><body style=\"background:#203a5f;color:#ffd166;font-family:sans-serif;padding:40px\"><h1>Firefox on seL4</h1><p id=\"p\">Marionette screenshot over the seL4 personality.</p><div style=\"width:320px;height:120px;background:#06d6a0\"></div></body></html>" > /tmp/page.html'
ENVX='export MOZ_REMOTE_ALLOW_SYSTEM_ACCESS=1 HOME=/tmp DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent GSETTINGS_BACKEND=memory NO_AT_BRIDGE=1 GTK_A11Y=none MOZ_HEADLESS=1 MOZ_DISABLE_CONTENT_SANDBOX=1 MOZ_DISABLE_GPU_SANDBOX=1 MOZ_CRASHREPORTER_DISABLE=1 MOZ_FORCE_DISABLE_E10S=1'
FFURL=${FFURL-file:///tmp/page.html}
CMD="hello_dyn; echo hello_rc_is_\$?; fsmap; /usr/lib/firefox/firefox-bin --version
rm -rf /tmp/ffprof; mkdir -p /tmp/ffprof; $PREFS
$PREFS2
$PAGE
$ENVX; /usr/lib/firefox/firefox-bin --headless --marionette --no-remote --profile /tmp/ffprof $FFURL; echo ff_rc_is_\$?; echo ZM_MARIONETTE_END"
CLIENT="python3 $SAND/marionette_client.py --url file:///tmp/page.html --out $SAND/evidence/shot-$N.png --timeout 600"
INITRD=$SAND/proj/out/root-task.elf TIMEOUT=${TIMEOUT:-1800} CLIENT_TIMEOUT=${CLIENT_TIMEOUT:-1200} CLIENT="$CLIENT" \
  python3 $SAND/run_marionette.py "$LOG" "$CMD" > "$CLOG" 2>&1
tail -25 "$CLOG"
