"""
Reset actions for the facilitator page.

Runs on the Beelink inside the engine process. Resets for the SOS server and
projectors go over SSH (same key auth as audio_access.py); resets for the
Beelink itself spawn detached Windows processes.

Everything runs in a background thread: the engine's HTTP server is
single-threaded and must answer immediately.
"""

import os
import re
import subprocess
import sys
import threading
import time

from config import get_config

config = get_config()

SOS_IP = config.get('sos.ip', '10.0.0.16')
SOS_USER = config.get('sos.user', 'sos')

SOS_START_SCRIPT = "~/sos-automation/sos_show_start.sh"
PROJECTOR_RESET_SCRIPT = "~/projectors/projector_reset.sh"
START_SDC_BAT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "start_sdc.bat")
OPS_LOG = "~/sos-automation/history/beelink_ops.log"

TARGETS = ("sos", "blink", "projectors", "all")
RESET_NAMES = {"sos": "SOS", "blink": "B-link", "projectors": "Projectors", "all": "Full system"}
MODES = ("software", "reboot")

# Fade out and shut SOS down over its automation port (127.0.0.1:2468 on the server).
SOS_SHUTDOWN_PY = r"""
import socket, time
try:
    s = socket.create_connection(("127.0.0.1", 2468), timeout=10)
    f = s.makefile("rw", newline="\n")
    for cmd, pause in (("enable", 0), ("fadeout 3", 4), ("shutdown", 0)):
        f.write(cmd + "\n"); f.flush()
        try:
            print("> %s  < %s" % (cmd, f.readline().strip()), flush=True)
        except Exception:
            print("> %s  < (connection closed)" % cmd, flush=True)
        time.sleep(pause)
    s.close()
except Exception as e:
    print("graceful shutdown skipped: %s" % e, flush=True)
"""

PORT_OPEN = "timeout 2 bash -c '</dev/tcp/127.0.0.1/2468' 2>/dev/null"


class ResetError(Exception):
    pass


class ResetManager:
    def __init__(self, engine):
        self.engine = engine
        self._lock = threading.Lock()
        self._state = {"state": "idle", "target": None, "mode": None, "message": ""}

    # ---------- public ----------

    def status(self):
        with self._lock:
            return dict(self._state)

    def is_running(self):
        return self.status()["state"] == "running"

    def start(self, target, mode):
        """Validate and launch a reset. Returns (ok, message)."""
        target = (target or "").lower()
        mode = (mode or "").lower()
        if target not in TARGETS:
            return False, f"Unknown reset target: {target}"
        if target in ("sos", "blink") and mode not in MODES:
            return False, "Mode must be 'software' or 'reboot'"
        if target in ("projectors", "all"):
            mode = "reboot" if target == "all" else "power-cycle"

        with self._lock:
            if self._state["state"] == "running":
                return False, "A reset is already running"
            self._state = {"state": "running", "target": target, "mode": mode,
                           "message": "Starting"}

        threading.Thread(target=self._run, args=(target, mode), daemon=True).start()
        return True, "Accepted"

    # ---------- plumbing ----------

    def _set(self, message=None, state=None):
        with self._lock:
            if message is not None:
                self._state["message"] = message
            if state is not None:
                self._state["state"] = state
        if message:
            print(f"[Reset] {message}")

    def _run(self, target, mode):
        what = f"{RESET_NAMES[target]} reset ({mode})"
        self.record(what, "Requested from facilitator page")
        try:
            if target == "sos":
                self._reset_sos(mode)
            elif target == "projectors":
                self._reset_projectors()
            elif target == "blink":
                self._reset_blink(mode)
            elif target == "all":
                self._reset_all()
            self._set("Done", state="idle")
        except ResetError as e:
            self._set(f"Failed: {e}", state="error")
            self.record(f"{what} failed", str(e)[:120], ok=False)
        except Exception as e:
            self._set(f"Failed: {e}", state="error")
            self.record(f"{what} failed", str(e)[:120], ok=False)

    def record(self, label, detail="", ok=True, attempts=1):
        """Append a Beelink operation to the SOS server's history log. Never raises."""
        clean = lambda s: re.sub(r"[^A-Za-z0-9 ().,:/_-]", "", s)
        line = f"|{'ok' if ok else 'fail'}|{clean(label)}|{clean(detail)}"
        cmd = ("mkdir -p ~/sos-automation/history && "
               f"echo \"$(date '+%F %T'){line}\" >> {OPS_LOG}")
        for i in range(attempts):
            try:
                code, _ = self._ssh(cmd, timeout=10)
                if code == 0:
                    return
            except Exception:
                pass
            if i + 1 < attempts:
                time.sleep(15)

    def _ssh(self, remote_cmd, timeout=15, stdin=None):
        """Run a command on the SOS server. Returns (returncode, stdout)."""
        cmd = [
            "ssh",
            "-o", "StrictHostKeyChecking=no",
            "-o", "BatchMode=yes",
            "-o", "PasswordAuthentication=no",
            "-o", "ConnectTimeout=5",
            "-o", "ServerAliveInterval=10",
        ]
        for name in ("id_rsa", "id_ed25519", "id_ecdsa"):
            key = os.path.join(os.path.expanduser("~"), ".ssh", name)
            if os.path.exists(key):
                cmd += ["-i", key]
                break
        cmd += [f"{SOS_USER}@{SOS_IP}", remote_cmd]
        try:
            result = subprocess.run(
                cmd,
                input=stdin.encode("utf-8") if stdin else None,
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                timeout=timeout,
            )
        except subprocess.TimeoutExpired:
            return 255, "timed out"
        return result.returncode, result.stdout.decode("utf-8", "ignore").strip()

    def _require_ssh(self):
        code, out = self._ssh("echo SSH_OK", timeout=15)
        if code != 0 or "SSH_OK" not in out:
            raise ResetError(f"Cannot reach the SOS server over SSH ({out[:80]})")

    def _resync_engine(self):
        self.engine.last_clip_name = None
        self.engine.current_slide = -1

    # ---------- SOS server ----------

    def _sos_graceful_shutdown(self):
        self._set("Fading out and shutting down SOS")
        code, out = self._ssh("python3 -", timeout=45, stdin=SOS_SHUTDOWN_PY)
        print(f"[Reset] SOS shutdown: {out}")
        # Wait for the port to close; force-kill if SOS ignores the shutdown.
        code, out = self._ssh(
            f"for i in $(seq 1 25); do {PORT_OPEN} || exit 0; sleep 1; done; "
            "pkill -x sos; sleep 3; exit 0",
            timeout=60,
        )

    def _sos_start(self):
        """Run the show-start script until it succeeds (it fails fast while no desktop is up)."""
        deadline = time.time() + 420
        attempt = 0
        while time.time() < deadline:
            attempt += 1
            self._set(f"Starting SOS and loading playlist (attempt {attempt})")
            code, out = self._ssh(
                f"setsid -w {SOS_START_SCRIPT} full </dev/null >/dev/null 2>&1; echo rc=$?",
                timeout=400,
            )
            if "rc=0" in out:
                return
            time.sleep(20)
        raise ResetError("SOS did not come back; check ~/sos-automation/logs on the server")

    def _reset_sos(self, mode):
        self._require_ssh()
        self._sos_graceful_shutdown()

        if mode == "software":
            self._sos_start()
        else:
            self._set("Rebooting the SOS server")
            code, out = self._ssh("sudo -n /usr/bin/systemctl reboot", timeout=20)
            if code not in (0, 255) and "password" in out.lower():
                raise ResetError("Server reboot needs the sudoers rule (see SERVER_SPEC.md)")
            self._wait_for_server_cycle()
            self._sos_start()

        self._reinit_audio()
        self._resync_engine()

    def _wait_for_server_cycle(self):
        self._set("Waiting for the server to go down")
        deadline = time.time() + 90
        while time.time() < deadline:
            code, _ = self._ssh("echo up", timeout=8)
            if code != 0:
                break
            time.sleep(3)
        self._set("Waiting for the server to come back")
        deadline = time.time() + 420
        while time.time() < deadline:
            code, out = self._ssh("echo up", timeout=8)
            if code == 0 and "up" in out:
                time.sleep(20)  # let the desktop session settle
                return
            time.sleep(5)
        raise ResetError("The server did not come back within 7 minutes")

    def _reinit_audio(self):
        audio = getattr(self.engine, "audio_controller", None)
        if audio is None:
            return
        self._set("Restarting audio player")
        try:
            audio.reinitialize()
        except Exception as e:
            print(f"[Reset] Audio re-init failed: {e}")

    # ---------- projectors ----------

    def _reset_projectors(self):
        self._require_ssh()
        self._set("Power-cycling projectors (about 5 minutes)")
        code, out = self._ssh(f"{PROJECTOR_RESET_SCRIPT}", timeout=600)
        if code != 0:
            raise ResetError("Projectors did not all come back on; see ~/projectors/projector_cron.log")

    # ---------- Beelink ----------

    def _reset_blink(self, mode):
        if sys.platform != "win32":
            raise ResetError("B-link reset only works on the Windows Beelink")

        if mode == "reboot":
            self._set("Rebooting the Beelink")
            time.sleep(2)  # let the page see the status
            subprocess.Popen(["shutdown", "/r", "/t", "5"])
            return

        if not os.path.exists(START_SDC_BAT):
            raise ResetError("start_sdc.bat is missing next to engine.py")
        self._set("Restarting the B-link software")
        flags = (subprocess.CREATE_NEW_CONSOLE
                 | subprocess.CREATE_NEW_PROCESS_GROUP
                 | getattr(subprocess, "CREATE_BREAKAWAY_FROM_JOB", 0))
        subprocess.Popen(["cmd", "/c", START_SDC_BAT, "6"], creationflags=flags,
                         close_fds=True)
        time.sleep(1)
        try:
            self.engine._cleanup()
        finally:
            os._exit(0)

    # ---------- everything ----------

    def _reset_all(self):
        """Projectors, then the SOS server, then the Beelink last."""
        self._reset_projectors()
        self._reset_sos("reboot")
        self._reset_blink("reboot")
