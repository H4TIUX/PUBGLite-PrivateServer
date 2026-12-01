@echo off
setlocal
title Join Erangel Solo LAN
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -STA -ExecutionPolicy Bypass -File "%~dp0Join-Erangel.ps1" %*
set "LAN_EXIT=%ERRORLEVEL%"
if not "%LAN_EXIT%"=="0" pause
exit /b %LAN_EXIT%
