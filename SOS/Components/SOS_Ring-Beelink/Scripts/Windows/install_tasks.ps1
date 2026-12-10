# install_tasks.ps1
# Registers the Windows Task Scheduler jobs for the ring PC (run once, as the user who
# is auto-logged-in on the Beelink; no admin needed):
#
#   powershell -ExecutionPolicy Bypass -File install_tasks.ps1
#   powershell -ExecutionPolicy Bypass -File install_tasks.ps1 -StartTime 07:45 -StopTime 23:15
#   powershell -ExecutionPolicy Bypass -File install_tasks.ps1 -Uninstall
#
# Start task: at logon, and daily at -StartTime (covers a PC that was left running).
#   It then waits for SOS to be ready before launching sdc.py.
# Stop task:  daily at -StopTime; stops sdc.py cleanly and shuts Windows down.
#
# Powering the PC on is NOT done here: a fully shut-down PC can only be woken by the BIOS.
# Set "Power On by RTC Alarm" (Beelink: Advanced > Wake Up) to ~07:50 daily.
# Also configure Windows autologon (Sysinternals Autologon or netplwiz) so the logon trigger fires.

param(
    [string]$StartTime = '07:50',
    [string]$StopTime  = '23:00',
    [switch]$Uninstall
)

$ErrorActionPreference = 'Stop'
$StartName = 'SOS Ring Start'
$StopName  = 'SOS Ring Stop'

if ($Uninstall) {
    foreach ($n in $StartName, $StopName) { Unregister-ScheduledTask -TaskName $n -Confirm:$false -ErrorAction SilentlyContinue }
    Write-Host 'Tasks removed.'
    return
}

$user = "$env:USERDOMAIN\$env:USERNAME"
$principal = New-ScheduledTaskPrincipal -UserId $user -LogonType Interactive -RunLevel Limited

function Script-Action($file, $extra = '') {
    $path = Join-Path $PSScriptRoot $file
    New-ScheduledTaskAction -Execute 'powershell.exe' `
        -Argument "-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File `"$path`" $extra"
}

$startSettings = New-ScheduledTaskSettingsSet -StartWhenAvailable -WakeToRun `
    -MultipleInstances IgnoreNew -ExecutionTimeLimit (New-TimeSpan -Hours 1) `
    -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries
$stopSettings = New-ScheduledTaskSettingsSet -MultipleInstances IgnoreNew `
    -ExecutionTimeLimit (New-TimeSpan -Minutes 10) -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries

$startTriggers = @(
    (New-ScheduledTaskTrigger -AtLogOn -User $user),
    (New-ScheduledTaskTrigger -Daily -At $StartTime)
)
$stopTrigger = New-ScheduledTaskTrigger -Daily -At $StopTime

Register-ScheduledTask -TaskName $StartName -Principal $principal -Settings $startSettings `
    -Trigger $startTriggers -Action (Script-Action 'sos_ring_start.ps1') -Force | Out-Null
Register-ScheduledTask -TaskName $StopName -Principal $principal -Settings $stopSettings `
    -Trigger $stopTrigger -Action (Script-Action 'sos_ring_stop.ps1') -Force | Out-Null

Write-Host "Registered '$StartName' (logon + daily $StartTime) and '$StopName' (daily $StopTime)."
Write-Host 'Reminder: set the BIOS RTC wake alarm and Windows autologon (see header of this file).'
