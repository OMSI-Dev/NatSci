# sos_ring_stop.ps1
# Stops the ring controller cleanly (Ctrl+C so sdc.py closes LibreOffice and audio),
# then shuts down Windows.
#
# Usage:
#   sos_ring_stop.ps1                   stop sdc.py, then shut down
#   sos_ring_stop.ps1 -Action Restart   stop sdc.py, then restart
#   sos_ring_stop.ps1 -Action None      stop sdc.py only

param([ValidateSet('Shutdown', 'Restart', 'None')][string]$Action = 'Shutdown')

$ErrorActionPreference = 'Stop'

# ---------------- settings ----------------
$GraceSecs  = 30     # time sdc.py gets to exit after Ctrl+C before it is killed
$LogDir     = Join-Path $env:USERPROFILE 'sos-automation\logs'
$PidFile    = Join-Path $env:USERPROFILE 'sos-automation\sdc.pid'
# ------------------------------------------

New-Item -ItemType Directory -Force -Path $LogDir | Out-Null
$Log = Join-Path $LogDir ("stop_{0:yyyy-MM-dd}.log" -f (Get-Date))
function Log($msg) { Add-Content -Path $Log -Value ("{0:yyyy-MM-dd HH:mm:ss} {1}" -f (Get-Date), $msg) }

Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class ConsoleCtrl {
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool AttachConsole(uint pid);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool FreeConsole();
    [DllImport("kernel32.dll")] static extern bool SetConsoleCtrlHandler(IntPtr handler, bool add);
    [DllImport("kernel32.dll")] static extern bool GenerateConsoleCtrlEvent(uint ctrlEvent, uint group);
    public static bool SendCtrlC(uint pid) {
        FreeConsole();
        if (!AttachConsole(pid)) return false;
        SetConsoleCtrlHandler(IntPtr.Zero, true);
        bool ok = GenerateConsoleCtrlEvent(0, 0);
        System.Threading.Thread.Sleep(200);
        FreeConsole();
        SetConsoleCtrlHandler(IntPtr.Zero, false);
        return ok;
    }
}
"@

Log "----- stop (action=$Action) -----"

$proc = $null
if (Test-Path $PidFile) {
    $id = [int](Get-Content $PidFile -ErrorAction SilentlyContinue)
    if ($id) { $proc = Get-Process -Id $id -ErrorAction SilentlyContinue }
}

if ($proc) {
    Log "sending Ctrl+C to sdc.py (pid $($proc.Id))"
    if (-not [ConsoleCtrl]::SendCtrlC([uint32]$proc.Id)) { Log 'could not deliver Ctrl+C' }
    if ($proc.WaitForExit($GraceSecs * 1000)) {
        Log 'sdc.py exited cleanly'
    } else {
        Log "sdc.py still running after ${GraceSecs}s; killing process tree"
        & taskkill.exe /PID $proc.Id /T /F | Out-Null
    }
} else {
    Log 'sdc.py not running'
}
Remove-Item $PidFile -ErrorAction SilentlyContinue

# sdc.py normally closes LibreOffice itself; clean up anything left over (incl. after a kill)
Get-Process soffice, soffice.bin -ErrorAction SilentlyContinue | ForEach-Object {
    Log "closing leftover $($_.ProcessName) (pid $($_.Id))"
    Stop-Process -Id $_.Id -Force -ErrorAction SilentlyContinue
}

switch ($Action) {
    'Shutdown' { Log 'shutting down in 15s'; & shutdown.exe /s /t 15 /c 'SOS nightly shutdown' }
    'Restart'  { Log 'restarting in 15s';    & shutdown.exe /r /t 15 /c 'SOS nightly restart' }
    'None'     { Log 'done; leaving Windows running' }
}
