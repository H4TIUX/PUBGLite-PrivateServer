@echo off
setlocal
title Stop Erangel LAN
if not exist "%~dp0State" mkdir "%~dp0State"
> "%~dp0State\lan-host-stop.request" echo stop
echo Stop requested for this LAN host.
echo The Host window will close after its own server exits.
exit /b 0
