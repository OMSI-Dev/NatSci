#!/bin/bash
# Usage: projector_cron.sh on|off
# Runs projector_control.py against all projectors and logs the result.

ACTION="$1"
DEPLOY_DIR="$HOME/projectors"
SCRIPT="$DEPLOY_DIR/projector_control.py"
LOG="$DEPLOY_DIR/projector_cron.log"
PROJECTOR_IPS="10.0.0.10 10.0.0.11 10.0.0.12 10.0.0.13"

if [[ "$ACTION" != "on" && "$ACTION" != "off" ]]; then
    echo "Usage: $0 on|off" >&2
    exit 1
fi

{
    echo "=== $(date '+%Y-%m-%d %H:%M:%S') projectors $ACTION ==="

    # Projectors' network side sleeps in standby; ping first so the first request isn't dropped.
    for ip in $PROJECTOR_IPS; do
        ping -c 2 -W 2 "$ip" > /dev/null 2>&1
    done
    sleep 5

    /usr/bin/python3 "$SCRIPT" "$ACTION"
    echo "exit code: $?"
} >> "$LOG" 2>&1
