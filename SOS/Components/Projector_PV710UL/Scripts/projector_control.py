#!/usr/bin/env python3
"""
Projector Control Script for PV710UL (controls all projectors PJ1-PJ4)
Usage:
    python projector_control.py on
    python projector_control.py off
    python projector_control.py status
"""

import requests
import sys
import time
from concurrent.futures import ThreadPoolExecutor

PROJECTORS = {
    "PJ1": "10.0.0.10",
    "PJ2": "10.0.0.11",
    "PJ3": "10.0.0.12",
    "PJ4": "10.0.0.13",
}

POWER_ON = "D=%05%02%00%00%00%00"
POWER_OFF = "D=%05%02%01%00%00%00"
STATUS_CHECK = "D=%06%00%BF%00%00%01%02"


def send_command(name, ip, command):
    """Send a command to one projector"""
    try:
        url = f"http://{ip}/cgi-bin/pjctrl.cgi.elf?{command}"
        response = requests.post(url, timeout=30)  # projectors can take ~11s to reply

        if response.status_code == 200:
            # Projector replies like "\n[32,191,1,...,36,]" (trailing comma, not valid JSON)
            try:
                return [int(x) for x in response.text.strip().strip("[]").split(",") if x.strip()]
            except ValueError:
                print(f"[{name}] Unparseable response: {response.text!r}")
                return None
        else:
            print(f"[{name}] Error: HTTP {response.status_code}")
            return None

    except requests.exceptions.RequestException as e:
        print(f"[{name}] Connection error: {e}")
        return None


def power_on(name, ip):
    """Turn projector on"""
    print(f"[{name}] Sending POWER ON command...")
    result = send_command(name, ip, POWER_ON)

    if not result:
        print(f"[{name}] Failed power on")
        return False

    print(f"[{name}] Waiting for projector...")

    for i in range(15):  # Check 15 times (30 seconds total)
        time.sleep(2)

        status = send_command(name, ip, STATUS_CHECK)
        if status and len(status) > 6 and status[6] in [3, 4]:
            print(f"[{name}] Power on success after {(i+1)*2} seconds!")
            return True

    print(f"[{name}] Timeout- projector may be still starting or cooling down")
    return False


def power_off(name, ip):
    """Turn projector off"""
    print(f"[{name}] Sending POWER OFF command...")
    result = send_command(name, ip, POWER_OFF)
    if result:
        print(f"[{name}] Power off success!")
        return True
    print(f"[{name}] Failed power off")
    return False


def get_power_state(name, ip):
    """Get current power state of projector"""
    result = send_command(name, ip, STATUS_CHECK)
    if result and len(result) > 6:
        # The 7th value in the response indicates the power state:
        # 3 or 4 = Power On, other values = Power Off/Standby
        return result[6] in [3, 4]
    return None  # Unknown/Error


def show_status(name, ip):
    raw = send_command(name, ip, STATUS_CHECK)
    state = None if not raw or len(raw) <= 6 else raw[6] in [3, 4]
    label = {True: "ON", False: "OFF/STANDBY", None: "UNKNOWN"}[state]
    print(f"[{name}] {label}  raw={raw}")
    return state


def run_all(func):
    """Run func(name, ip) against every projector in parallel"""
    with ThreadPoolExecutor(max_workers=len(PROJECTORS)) as pool:
        futures = {name: pool.submit(func, name, ip) for name, ip in PROJECTORS.items()}
        return {name: f.result() for name, f in futures.items()}


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        sys.exit(1)

    command = sys.argv[1].lower()  # for calling script in terminal with a command following

    if command == "on":
        run_all(power_on)
    elif command == "off":
        run_all(power_off)
    elif command == "status":
        run_all(show_status)
    else:
        print(f"Unknown command: {command}")
        print(__doc__)
        sys.exit(1)


if __name__ == "__main__":
    main()
