# sos_ring_start.ps1
# Waits for the SOS server to finish starting (automation port up AND a playlist loaded),
# then launches the ring controller (sdc.py) in its own console window.
#
# Run from Task Scheduler in the logged-in desktop session (see install_tasks.ps1).
# Needs Windows autologon: sdc.py opens LibreOffice and PyQt overlays on the desktop.
# Safe to run repeatedly: does nothing if sdc.py is already running.

$ErrorActionPreference = 'Stop'

# ---------------- settings ----------------
$SdcDir      = (Resolve-Path (Join-Path $PSScriptRoot '..\..\main')).Path   # folder containing sdc.py
$PythonExe   = ''        # leave empty to auto-detect; or set full path to python.exe
$SosHost     = '10.0.0.16'
$SosPort     = 2468
$WaitSecs    = 2700      # max time to wait for SOS (45 min covers a late 8am start)
$SettleSecs  = 15        # extra pause after the playlist appears
$VerifySecs  = 90        # after launch, confirm sdc.py is still alive this long after
$MaxLaunches = 3         # relaunch attempts if sdc.py exits during the verify window
$LogDir      = Join-Path $env:USERPROFILE 'sos-automation\logs'
$PidFile     = Join-Path $env:USERPROFILE 'sos-automation\sdc.pid'
$KeepDays    = 30
# ------------------------------------------

New-Item -ItemType Directory -Force -Path $LogDir | Out-Null
$Log = Join-Path $LogDir ("start_{0:yyyy-MM-dd}.log" -f (Get-Date))
function Log($msg) { Add-Content -Path $Log -Value ("{0:yyyy-MM-dd HH:mm:ss} {1}" -f (Get-Date), $msg) }
Get-ChildItem $LogDir -Filter *.log | Where-Object LastWriteTime -lt (Get-Date).AddDays(-$KeepDays) | Remove-Item -Force -ErrorAction SilentlyContinue

function Get-SdcProcess {
    if (-not (Test-Path $PidFile)) { return $null }
    $id = [int](Get-Content $PidFile -ErrorAction SilentlyContinue)
    if (-not $id) { return $null }
    Get-Process -Id $id -ErrorAction SilentlyContinue
}

# Returns the reply to get_playlist_name, or $null if SOS isn't reachable / has no playlist yet.
function Get-SosPlaylist {
    $client = New-Object System.Net.Sockets.TcpClient
    try {
        $iar = $client.BeginConnect($SosHost, $SosPort, $null, $null)
        if (-not $iar.AsyncWaitHandle.WaitOne(3000) -or -not $client.Connected) { return $null }
        $client.EndConnect($iar)
        $client.ReceiveTimeout = 3000
        $stream = $client.GetStream()
        $buf = New-Object byte[] 4096
        foreach ($cmd in 'enable', 'get_playlist_name') {
            $bytes = [Text.Encoding]::ASCII.GetBytes("$cmd`n")
            $stream.Write($bytes, 0, $bytes.Length)
            $n = $stream.Read($buf, 0, $buf.Length)
            $reply = [Text.Encoding]::UTF8.GetString($buf, 0, $n).Trim()
        }
        if ($reply -match '\.sos$') { return $reply }
        return $null
    } catch {
        return $null
    } finally {
        $client.Close()
    }
}

Log '----- start -----'

if (Get-SdcProcess) { Log 'sdc.py already running; nothing to do'; exit 0 }

if (-not (Test-Path (Join-Path $SdcDir 'sdc.py'))) { Log "ERROR: sdc.py not found in $SdcDir"; exit 1 }

if (-not $PythonExe) {
    $cmd = Get-Command python.exe -ErrorAction SilentlyContinue
    if ($cmd) { $PythonExe = $cmd.Source }
    elseif (Get-Command py.exe -ErrorAction SilentlyContinue) { $PythonExe = (& py.exe -3 -c 'import sys; print(sys.executable)').Trim() }
}
if (-not $PythonExe -or -not (Test-Path $PythonExe)) { Log 'ERROR: python.exe not found; set $PythonExe at the top of this script'; exit 1 }

# --- wait for SOS ---
Log "waiting for SOS playlist at ${SosHost}:${SosPort} (up to ${WaitSecs}s)"
$waited = 0
$playlist = $null
while (-not ($playlist = Get-SosPlaylist)) {
    if ($waited -ge $WaitSecs) { Log "ERROR: SOS not ready within ${WaitSecs}s"; exit 1 }
    Start-Sleep -Seconds 10; $waited += 10
}
Log "SOS ready after ~${waited}s (playlist: $playlist); settling ${SettleSecs}s"
Start-Sleep -Seconds $SettleSecs

# --- launch sdc.py, retrying if it dies right away (e.g. SOS hiccup during its init) ---
for ($attempt = 1; $attempt -le $MaxLaunches; $attempt++) {
    Log "launching sdc.py (attempt $attempt): $PythonExe"
    $proc = Start-Process -FilePath $PythonExe -ArgumentList 'sdc.py' -WorkingDirectory $SdcDir -PassThru
    Set-Content -Path $PidFile -Value $proc.Id

    if ($proc.WaitForExit($VerifySecs * 1000)) {
        Log "sdc.py exited within ${VerifySecs}s (code $($proc.ExitCode))"
        Remove-Item $PidFile -ErrorAction SilentlyContinue
        Start-Sleep -Seconds 20
        continue
    }
    Log "sdc.py running (pid $($proc.Id)); done OK"
    exit 0
}
Log "ERROR: sdc.py failed to stay up after $MaxLaunches attempts"
exit 1
