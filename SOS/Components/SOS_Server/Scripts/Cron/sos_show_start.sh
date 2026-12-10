#!/usr/bin/env bash
# sos_show_start.sh
# Launches Science On a Sphere (`sos -s`) into the logged-in desktop session,
# waits until the SOS Automation Interface (TCP 2468) is ready, then:
#   enable -> open_playlist -> set_auto_presentation_mode 1 -> play 1
#
# Run from the SOS user's crontab (NOT root). Requires desktop autologin.
#
# Usage:
#   sos_show_start.sh            full run: launch SOS if needed, then start playlist
#   sos_show_start.sh api-only   skip launching; only send the playlist commands
#   sos_show_start.sh check      only report whether the display and SOS port are up

set -uo pipefail

# ---------------- settings ----------------
SOS_BIN=""           # leave empty to auto-detect; or set the full path from `type sos`
SOS_ARGS="-s"
PLAYLIST="/home/sos/sosrc/Batch1_2026.sos"
SOS_HOST="127.0.0.1"
SOS_PORT=2468
WAIT_SECS=300        # max time to wait for SOS to start accepting commands
SETTLE_SECS=15       # extra pause after the port opens, so SOS finishes loading
LOG_DIR="$HOME/sos-automation/logs"
KEEP_DAYS=30         # delete logs older than this
# ------------------------------------------

MODE="${1:-full}"
mkdir -p "$LOG_DIR"
LOG="$LOG_DIR/start_$(date +%F).log"
exec >>"$LOG" 2>&1
log() { echo "$(date '+%F %T') [$MODE] $*"; }
find "$LOG_DIR" -name '*.log' -mtime +"$KEEP_DAYS" -delete 2>/dev/null

# --- give cron access to the logged-in desktop (Xorg session on :0) ---
UID_NUM="$(id -u)"
export DISPLAY=":0"
export XDG_RUNTIME_DIR="/run/user/$UID_NUM"
export DBUS_SESSION_BUS_ADDRESS="unix:path=$XDG_RUNTIME_DIR/bus"
if [ -z "${XAUTHORITY:-}" ]; then
  for f in "$XDG_RUNTIME_DIR/gdm/Xauthority" "$HOME/.Xauthority"; do
    if [ -f "$f" ]; then export XAUTHORITY="$f"; break; fi
  done
fi

display_up() {
  if command -v xset >/dev/null 2>&1; then
    xset q >/dev/null 2>&1
  else
    [ -S /tmp/.X11-unix/X0 ] && [ -n "${XAUTHORITY:-}" ]
  fi
}
port_open() { timeout 2 bash -c "</dev/tcp/$SOS_HOST/$SOS_PORT" 2>/dev/null; }

# --- find the sos program (cron's PATH is only /usr/bin:/bin) ---
if [ -z "$SOS_BIN" ]; then
  # ask a login shell, which loads the same PATH you get when you SSH in
  SOS_BIN="$(bash -lc 'command -v sos' 2>/dev/null | tail -n1)"
fi
if [ -z "$SOS_BIN" ] || [ ! -x "$SOS_BIN" ]; then
  for p in /usr/local/bin/sos /usr/bin/sos /shared/sos/bin/sos "$HOME/bin/sos" "$HOME/.local/bin/sos"; do
    if [ -x "$p" ]; then SOS_BIN="$p"; break; fi
  done
fi

log "----- start (user=$(whoami), sos=${SOS_BIN:-NOT FOUND}, XAUTHORITY=${XAUTHORITY:-none}) -----"

if [ "$MODE" = "check" ]; then
  [ -x "${SOS_BIN:-/nonexistent}" ] && log "sos program found: $SOS_BIN" || log "sos program NOT found: set SOS_BIN at the top of this script"
  [ -r "$PLAYLIST" ] && log "playlist readable: $PLAYLIST" || log "playlist NOT readable: $PLAYLIST"
  display_up && log "display :0 reachable" || log "display :0 NOT reachable (is the user logged in on Xorg?)"
  port_open  && log "SOS port $SOS_PORT open" || log "SOS port $SOS_PORT closed"
  exit 0
fi

if [ ! -r "$PLAYLIST" ]; then
  log "WARNING: playlist $PLAYLIST not readable by $(whoami); SOS may reject it"
fi

# --- 1. launch SOS (unless it's already up) ---
if [ "$MODE" = "full" ]; then
  if port_open; then
    log "SOS already running (port $SOS_PORT open); not launching a second copy"
  else
    if ! display_up; then
      log "ERROR: no desktop session on :0. Is autologin set up and is the session Xorg?"
      exit 1
    fi
    if [ ! -x "${SOS_BIN:-/nonexistent}" ]; then
      log "ERROR: can't find the sos program. Run 'type sos' and put its full path in SOS_BIN."
      exit 1
    fi
    log "launching: $SOS_BIN $SOS_ARGS"
    cd "$HOME" || exit 1
    setsid nohup "$SOS_BIN" $SOS_ARGS >>"$LOG_DIR/sos_output_$(date +%F).log" 2>&1 </dev/null &
  fi
fi

# --- 2. wait for the automation port ---
waited=0
until port_open; do
  if [ "$waited" -ge "$WAIT_SECS" ]; then
    log "ERROR: SOS did not open port $SOS_PORT within ${WAIT_SECS}s"
    exit 1
  fi
  sleep 5; waited=$((waited + 5))
done
log "port $SOS_PORT open after ~${waited}s; settling ${SETTLE_SECS}s"
sleep "$SETTLE_SECS"

# --- 3. send playlist commands ---
python3 - "$SOS_HOST" "$SOS_PORT" "$PLAYLIST" <<'PY'
import socket, sys, time
from datetime import datetime

host, port, playlist = sys.argv[1], int(sys.argv[2]), sys.argv[3]
cmds = [
    f"open_playlist {playlist}",
    "set_auto_presentation_mode 1",
    "play 1",
]

def log(msg):
    print(f"{datetime.now():%F %T} [api] {msg}", flush=True)

def session():
    s = socket.create_connection((host, port), timeout=30)
    f = s.makefile("rw", newline="\n")
    def send(cmd):
        f.write(cmd + "\n"); f.flush()
        reply = f.readline().strip()
        log(f"> {cmd}  < {reply or '(no reply)'}")
        return reply
    return s, send

for attempt in (1, 2):
    try:
        s, send = session()
        if send("enable").startswith("E"):
            raise RuntimeError("enable rejected")
        for c in cmds:
            r = send(c)
            if r.startswith("E") or r == "":
                raise RuntimeError(f"'{c}' failed: {r or 'no reply'}")
        try:
            send("exit")
        except Exception:
            pass
        s.close()
        log("playlist loaded, auto-presentation on, clip 1 playing")
        sys.exit(0)
    except Exception as e:
        log(f"attempt {attempt} failed: {e}")
        if attempt == 1:
            time.sleep(20)
sys.exit(1)
PY
rc=$?
[ "$rc" -eq 0 ] && log "done OK" || log "ERROR: API commands failed (rc=$rc)"
exit "$rc"
