#!/bin/sh
# ff-childcap boot driver (guest marionette client), same guest command as
# ff-marionette's run_marionette_guest.sh.  Usage: ./run_guest.sh N [TIMEOUT]
set -eu
SAND=/tmp/opencode/sel4-direct7/ff-childcap
N=${1:-1}
LOG=$SAND/logs/childcap-boot-$N.log
mkdir -p "$SAND/logs"
echo "START $(date +%s) $(date)" > "$LOG.time"
trap 'echo "END $(date +%s) $(date)" >> "$LOG.time"' EXIT
PREFS='printf "user_pref(\"network.dns.disableIPv6\", true);\nuser_pref(\"browser.shell.checkDefaultBrowser\", false);\nuser_pref(\"browser.aboutwelcome.enabled\", false);\nuser_pref(\"datareporting.policy.dataSubmissionEnabled\", false);\nuser_pref(\"toolkit.telemetry.enabled\", false);\nuser_pref(\"app.update.disabledForTesting\", true);\nuser_pref(\"browser.cache.disk.enable\", false);\nuser_pref(\"network.captive-portal-service.enabled\", false);\nuser_pref(\"network.connectivity-service.enabled\", false);\nuser_pref(\"browser.dom.window.dump.enabled\", true);\nuser_pref(\"extensions.webextensions.remote\", false);\n" > /tmp/ffprof/user.js'
PREFS2='printf "user_pref(\"marionette.port\", 2828);\nuser_pref(\"dom.ipc.forkserver.enable\", false);\nuser_pref(\"toolkit.startup.max_resumed_crashes\", -1);\nuser_pref(\"layers.gpu-process.enabled\", false);\nuser_pref(\"gfx.webrender.software\", true);\nuser_pref(\"fission.autostart\", false);\nuser_pref(\"dom.ipc.processCount\", 1);\nuser_pref(\"remote.log.level\", \"Debug\");\nuser_pref(\"services.settings.server\", \"\");\nuser_pref(\"browser.newtab.preload\", false);\nuser_pref(\"browser.newtabpage.enabled\", false);\nuser_pref(\"browser.startup.page\", 0);\nuser_pref(\"browser.startup.homepage\", \"about:blank\");\n" >> /tmp/ffprof/user.js'
PAGE='printf "<html><body style=\"background:#203a5f;color:#ffd166;font-family:sans-serif;padding:40px\"><h1>Firefox on seL4</h1><p id=\"p\">Marionette screenshot over the seL4 personality.</p><div style=\"width:320px;height:120px;background:#06d6a0\"></div></body></html>" > /tmp/page.html'
ENVX='export MOZ_REMOTE_ALLOW_SYSTEM_ACCESS=1 HOME=/tmp DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent GSETTINGS_BACKEND=memory NO_AT_BRIDGE=1 GTK_A11Y=none MOZ_HEADLESS=1 MOZ_DISABLE_CONTENT_SANDBOX=1 MOZ_DISABLE_GPU_SANDBOX=1 MOZ_CRASHREPORTER_DISABLE=1 MOZ_DISABLE_NONLOCAL_CONNECTIONS=1'
FFURL=${FFURL-about:blank}
E10SEXTRA=${E10S_OFF:+MOZ_FORCE_DISABLE_E10S=1}
MARARGS=${MARARGS-}
CMD="hello_dyn; echo hello_rc_is_\$?; fsmap; /usr/lib/firefox/firefox-bin --version
rm -rf /tmp/ffprof; mkdir -p /tmp/ffprof; $PREFS
$PREFS2
$PAGE
$ENVX $E10SEXTRA; /usr/lib/firefox/firefox-bin --headless --marionette --no-remote --profile /tmp/ffprof $FFURL & echo ff_pid=\$!
marclient $MARARGS file:///tmp/page.html; echo mar_rc=\$?
sleep 3; echo ZM_MARIONETTE_END"
INITRD=$SAND/proj/out/root-task.elf TIMEOUT=${2:-${TIMEOUT:-1500}} \
  python3 $SAND/run_marionette.py "$LOG" "$CMD"
