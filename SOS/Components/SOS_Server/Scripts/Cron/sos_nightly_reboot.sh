#!/usr/bin/env bash
# sos_nightly_reboot.sh
# Fades out and shuts down SOS cleanly over the automation interface (if running),
# then reboots the machine. Run from ROOT's crontab.

LOG="/var/log/sos-nightly-reboot.log"
exec >>"$LOG" 2>&1
log() { echo "$(date '+%F %T') $*"; }

log "----- nightly reboot -----"

if timeout 2 bash -c '</dev/tcp/127.0.0.1/2468' 2>/dev/null; then
  log "SOS running: fading out and shutting down"
  timeout 30 python3 - <<'PY'
import socket, time
try:
    s = socket.create_connection(("127.0.0.1", 2468), timeout=10)
    f = s.makefile("rw", newline="\n")
    for cmd, pause in (("enable", 0), ("fadeout 3", 4), ("shutdown", 0)):
        f.write(cmd + "\n"); f.flush()
        try:
            print(f"> {cmd}  < {f.readline().strip()}", flush=True)
        except Exception:
            print(f"> {cmd}  < (connection closed)", flush=True)
        time.sleep(pause)
    s.close()
except Exception as e:
    print(f"graceful shutdown skipped: {e}", flush=True)
PY
  sleep 10
else
  log "SOS not running"
fi

log "rebooting now"
sync
/usr/bin/systemctl reboot
