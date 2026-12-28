@echo off
rem start_sdc.bat [delay_seconds]
rem Kills leftover LibreOffice/sdc processes, then launches the SDC app.
rem Also used from the Windows Startup folder so the engine returns after a reboot.

if not "%~1"=="" timeout /t %~1 /nobreak >nul

taskkill /f /im soffice.exe >nul 2>&1
taskkill /f /im soffice.bin >nul 2>&1

cd /d C:\OMSI\App\main
python sdc.py
