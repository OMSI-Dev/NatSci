#!/usr/bin/env python3
"""Build /var/www/sos/history.json for the facilitator page. Run from cron every minute.

Sources:
  - server reboots         `last -x` (wtmp)
  - SOS software starts    ~/sos-automation/logs/start_*.log
  - projector cycles       ~/projectors/projector_cron.log
  - Beelink on/off         Windows System event log, read over SSH (every BEELINK_REFRESH_S)
  - Beelink online/offline gaps in the engine's once-a-second SSH logins (sshd journal)
  - Beelink operations     ~/sos-automation/history/beelink_ops.log (written by the engine over SSH)
Events are merged into a persistent archive so they outlive the log pruning.
Timestamps are local "YYYY-MM-DD HH:MM:SS" strings.
"""
import base64
import glob
import json
import os
import re
import subprocess
import time
from datetime import datetime

HOME = os.path.expanduser("~")
OUT = "/var/www/sos/history.json"
HIST_DIR = os.path.join(HOME, "sos-automation", "history")
ARCHIVE = os.path.join(HIST_DIR, "events.json")
BEELINK_CACHE = os.path.join(HIST_DIR, "beelink_events.json")
BEELINK_OPS_LOG = os.path.join(HIST_DIR, "beelink_ops.log")
BEELINK_SEEN = os.path.join(HIST_DIR, "beelink_seen.json")
BEELINK_GAP_S = 300  # engine logs in about once a second; normal gaps stay under ~100s
START_LOGS = os.path.join(HOME, "sos-automation", "logs", "start_*.log")
PROJECTOR_LOG = os.path.join(HOME, "projectors", "projector_cron.log")

BEELINK_HOST = "10.0.0.17"
BEELINK_USER = "sosdemo"
BEELINK_KEY = os.path.join(HOME, ".ssh", "id_ed25519")
BEELINK_REFRESH_S = 600
BEELINK_LOOKBACK_DAYS = 60
MAX_EVENTS = 2000

NOW = lambda: time.strftime("%Y-%m-%d %H:%M:%S")
FMT = "%Y-%m-%d %H:%M:%S"

PS_SCRIPT = (
    "$e = Get-WinEvent -FilterHashtable @{LogName='System';Id=6005,6006,6008,1074;"
    "StartTime=(Get-Date).AddDays(-%d)} -ErrorAction SilentlyContinue;"
    "$r = @($e | ForEach-Object { [pscustomobject]@{t=$_.TimeCreated.ToString('yyyy-MM-dd HH:mm:ss');"
    "id=$_.Id;m=$_.Message.Substring(0,[Math]::Min(400,$_.Message.Length))} });"
    "if ($r.Count -eq 0) { '[]' } else { ConvertTo-Json -InputObject $r -Compress }"
) % BEELINK_LOOKBACK_DAYS


def read_json(path, default):
    try:
        with open(path) as f:
            return json.load(f)
    except Exception:
        return default


def write_json(path, data):
    tmp = path + ".tmp"
    with open(tmp, "w") as f:
        json.dump(data, f)
    os.chmod(tmp, 0o664)
    os.replace(tmp, path)


def fetch_beelink():
    """Query the Beelink's System log over SSH. Returns raw event dicts or raises."""
    encoded = base64.b64encode(PS_SCRIPT.encode("utf-16-le")).decode()
    cmd = ["ssh", "-i", BEELINK_KEY, "-o", "IdentitiesOnly=yes", "-o", "BatchMode=yes",
           "-o", "ConnectTimeout=5", "-o", "StrictHostKeyChecking=accept-new",
           f"{BEELINK_USER}@{BEELINK_HOST}",
           "powershell", "-NoProfile", "-NonInteractive", "-EncodedCommand", encoded]
    r = subprocess.run(cmd, capture_output=True, text=True, timeout=45)
    if r.returncode != 0:
        msg = (r.stderr.strip().splitlines() or [f"ssh exit {r.returncode}"])[-1]
        raise RuntimeError(msg[:160])
    data = json.loads(r.stdout.strip() or "[]")
    return data if isinstance(data, list) else [data]


def beelink_status_and_events():
    cache = read_json(BEELINK_CACHE, {"fetched": 0, "ok": False, "error": "not checked yet", "raw": []})
    if time.time() - cache.get("fetched", 0) >= BEELINK_REFRESH_S:
        try:
            cache = {"fetched": time.time(), "checked": NOW(), "ok": True, "error": "", "raw": fetch_beelink()}
        except Exception as e:
            cache["fetched"] = time.time()
            cache["checked"] = NOW()
            cache["ok"] = False
            cache["error"] = str(e)
        write_json(BEELINK_CACHE, cache)

    raw = sorted(cache.get("raw", []), key=lambda x: x["t"])
    ev = []
    for e in raw:
        if e["id"] == 6005:
            ev.append({"ts": e["t"], "kind": "beelink", "label": "Beelink started", "detail": "", "ok": True})
        elif e["id"] == 6008:
            ev.append({"ts": e["t"], "kind": "beelink", "label": "Beelink shut down unexpectedly",
                       "detail": "Noticed at next startup", "ok": False})
        elif e["id"] == 6006:
            detail = ""
            t = datetime.strptime(e["t"], FMT)
            for p in raw:
                if p["id"] != 1074:
                    continue
                age = (t - datetime.strptime(p["t"], FMT)).total_seconds()
                if 0 <= age <= 600:
                    m = re.search(r"Shutdown Type:\s*([A-Za-z ]+)", p.get("m", ""))
                    if m:
                        detail = m.group(1).strip().capitalize()
            ev.append({"ts": e["t"], "kind": "beelink", "label": "Beelink shut off", "detail": detail, "ok": True})
    status = {"ok": bool(cache.get("ok")), "checked": cache.get("checked", ""), "error": cache.get("error", "")}
    return status, ev


def fmt_dur(sec):
    m = int(sec // 60)
    d, m = divmod(m, 1440)
    h, m = divmod(m, 60)
    parts = ([f"{d}d"] if d else []) + ([f"{h}h"] if h else []) + ([f"{m}m"] if m or not (d or h) else [])
    return " ".join(parts[:2])


def beelink_presence_events():
    """Online/offline periods of the Beelink app, from gaps in its SSH logins to this server."""
    state = read_json(BEELINK_SEEN, {"last": None})
    last = datetime.strptime(state["last"], FMT) if state.get("last") else None
    since = state["last"] if last else "-30 days"
    out = subprocess.run(
        ["journalctl", "-u", "ssh", "--since", since, "--no-pager", "-o", "short-iso",
         "-g", "Accepted publickey for sos from 10.0.0.17"],
        capture_output=True, text=True, timeout=60).stdout
    stamps = []
    for line in out.splitlines():
        m = re.match(r"(\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d)", line)
        if m:
            stamps.append(datetime.strptime(m.group(1), "%Y-%m-%dT%H:%M:%S"))
    ev = []
    for t in sorted(stamps):
        if last and (t - last).total_seconds() > BEELINK_GAP_S:
            gap = (t - last).total_seconds()
            ev.append({"ts": last.strftime(FMT), "kind": "beelink", "label": "went offline",
                       "detail": "no contact for " + fmt_dur(gap), "ok": True})
            ev.append({"ts": t.strftime(FMT), "kind": "beelink", "label": "came online",
                       "detail": "after " + fmt_dur(gap) + " offline", "ok": True})
        if not last or t > last:
            last = t
    if last:
        idle = (datetime.now() - last).total_seconds()
        if idle > BEELINK_GAP_S:
            ev.append({"ts": last.strftime(FMT), "kind": "beelink", "label": "went offline",
                       "detail": "no contact for " + fmt_dur(idle), "ok": True})
        write_json(BEELINK_SEEN, {"last": last.strftime(FMT)})
    return ev


def beelink_ops_events():
    """Operations the Beelink engine logged itself (app start, reset requests/failures)."""
    ev = []
    try:
        lines = open(BEELINK_OPS_LOG, errors="replace").read().splitlines()
    except OSError:
        return ev
    for line in lines:
        parts = line.split("|")
        if len(parts) >= 3 and re.match(r"^\d{4}-\d\d-\d\d \d\d:\d\d:\d\d$", parts[0]):
            ev.append({"ts": parts[0], "kind": "beelink", "label": parts[2],
                       "detail": parts[3] if len(parts) > 3 else "", "ok": parts[1] == "ok"})
    return ev


def server_events():
    ev = []
    out = subprocess.run(["last", "-x", "-F", "reboot", "shutdown"],
                         env={"LC_ALL": "C", "PATH": os.environ.get("PATH", "")},
                         capture_output=True, text=True, timeout=10).stdout
    date_re = re.compile(r"[A-Z][a-z]{2} [A-Z][a-z]{2} +\d+ \d\d:\d\d:\d\d \d{4}")
    parse = lambda s: datetime.strptime(re.sub(r" +", " ", s), "%a %b %d %H:%M:%S %Y")
    lines = [l for l in out.splitlines() if l.startswith(("reboot", "shutdown"))]
    for i, line in enumerate(lines):
        if not line.startswith("reboot"):
            continue
        m = date_re.search(line)
        if not m:
            continue
        nxt = lines[i + 1] if i + 1 < len(lines) else ""
        detail = ""
        if nxt.startswith("shutdown"):
            dm = date_re.search(nxt)
            if dm:
                down = parse(dm.group(0))
                if down.hour == 1 and down.minute <= 2:
                    detail = "Nightly reboot"
        elif nxt:
            detail = "No clean shutdown recorded"
        ev.append({"ts": parse(m.group(0)).strftime(FMT), "kind": "server",
                   "label": "Server rebooted", "detail": detail, "ok": True})
    return ev


def finish_sos(run):
    ts = run["ts"]
    if run["ok"] is True:
        return {"ts": ts, "kind": "sos", "label": "SOS software started",
                "detail": "Scheduled start" if ts[11:16] == "08:00" else "Restart", "ok": True}
    return {"ts": ts, "kind": "sos", "label": "SOS software start failed",
            "detail": "Playlist did not load" if run["ok"] is False else "Did not finish", "ok": False}


def sos_events():
    ev = []
    line_re = re.compile(r"^(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d) \[(\w+)\] (.*)$")
    for path in sorted(glob.glob(START_LOGS)):
        run = None
        for line in open(path, errors="replace").read().splitlines():
            m = line_re.match(line)
            if not m:
                continue
            ts, _mode, msg = m.groups()
            if msg.startswith("----- start"):
                if run and run["launched"]:
                    ev.append(finish_sos(run))
                run = {"ts": None, "launched": False, "ok": None}
            elif run is None:
                continue
            elif msg.startswith("launching:"):
                run["launched"] = True
                run["ts"] = ts
            elif msg == "done OK":
                run["ok"] = True
            elif msg.startswith("ERROR"):
                run["ok"] = False
        if run and run["launched"]:
            ev.append(finish_sos(run))
    return ev


def projector_events():
    ev = []
    head = re.compile(r"^=== (\d{4}-\d\d-\d\d \d\d:\d\d:\d\d) projectors (on|off|RESET) ===")
    names = {"on": "turned on", "off": "turned off", "RESET": "power-cycled"}
    cur = None
    lines = open(PROJECTOR_LOG, errors="replace").read().splitlines()
    for line in lines + ["=== end ==="]:
        m = head.match(line)
        if m or line == "=== end ===":
            if cur and cur["code"] is not None:
                ok = cur["code"] == 0
                what = names[cur["what"]]
                ev.append({"ts": cur["ts"], "kind": "projector",
                           "label": f"Projectors {what}" if ok else f"Projectors failed: {what}",
                           "detail": "", "ok": ok})
            cur = {"ts": m.group(1), "what": m.group(2), "code": None} if m else None
        elif cur:
            c = re.match(r"^exit code: (\d+)", line)
            if c:
                cur["code"] = int(c.group(1))
    return ev


def main():
    os.makedirs(HIST_DIR, exist_ok=True)
    fresh = []
    beelink = {"ok": False, "checked": "", "error": "unknown"}
    try:
        beelink, bev = beelink_status_and_events()
        fresh += bev
    except Exception as e:
        beelink["error"] = str(e)[:160]
    for fn in (server_events, sos_events, projector_events, beelink_ops_events, beelink_presence_events):
        try:
            fresh += fn()
        except Exception:
            pass

    merged = {}
    for e in read_json(ARCHIVE, []) + fresh:
        merged[(e["ts"], e["kind"], e["label"])] = e
    events = sorted(merged.values(), key=lambda e: e["ts"], reverse=True)[:MAX_EVENTS]
    write_json(ARCHIVE, events)
    write_json(OUT, {"generated": NOW(), "beelink": beelink, "events": events})


if __name__ == "__main__":
    main()
