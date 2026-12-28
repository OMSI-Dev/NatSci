#!/bin/bash
# Usage: projector_reset.sh
# Power-cycles all projectors: off, wait out the cool-down, then on (retrying
# until every projector reports ON or the time limit is hit).
# Deploy to ~/projectors/ next to projector_control.py. Logs to projector_cron.log.

DEPLOY_DIR="$HOME/projectors"
SCRIPT="$DEPLOY_DIR/projector_control.py"
LOG="$DEPLOY_DIR/projector_cron.log"
PROJECTOR_IPS="10.0.0.10 10.0.0.11 10.0.0.12 10.0.0.13"
PROJECTOR_COUNT=4
MIN_COOLDOWN=60     # seconds to wait after "off" before the first "on" attempt
RETRY_EVERY=20      # seconds between "on" attempts
MAX_WAIT=480        # give up after this many seconds in total

wake() {
    for ip in $PROJECTOR_IPS; do
        ping -c 2 -W 2 "$ip" > /dev/null 2>&1
    done
    sleep 5
}

all_on() {
    local n
    n=$(/usr/bin/python3 "$SCRIPT" status | grep -c '\] ON ')
    [ "$n" -eq "$PROJECTOR_COUNT" ]
}

{
    echo "=== $(date '+%Y-%m-%d %H:%M:%S') projectors RESET ==="
    start=$(date +%s)

    wake
    /usr/bin/python3 "$SCRIPT" off
    echo "off sent; waiting ${MIN_COOLDOWN}s for cool-down"
    sleep "$MIN_COOLDOWN"

    rc=1
    while [ $(( $(date +%s) - start )) -lt "$MAX_WAIT" ]; do
        wake
        /usr/bin/python3 "$SCRIPT" on
        if all_on; then
            rc=0
            break
        fi
        echo "not all projectors on yet; retrying in ${RETRY_EVERY}s"
        sleep "$RETRY_EVERY"
    done

    [ "$rc" -eq 0 ] && echo "all projectors ON" || echo "ERROR: projectors did not all come back on"
    echo "exit code: $rc"
} >> "$LOG" 2>&1

exit "${rc:-1}"
