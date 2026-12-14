@echo off
setlocal
title Join Erangel Solo LAN
set "LAN_DIR=%~dp0"
set "LAN_APP=%~dp0Join-Erangel.exe"
if exist "%LAN_APP%" goto run

set "LAN_CSC=%SystemRoot%\Microsoft.NET\Framework64\v4.0.30319\csc.exe"
if not exist "%LAN_CSC%" goto nocompiler
"%LAN_CSC%" /nologo /platform:x64 /target:exe /out:"%LAN_APP%" /r:System.dll /r:System.Core.dll /r:System.Web.Extensions.dll /r:System.Windows.Forms.dll /r:System.Drawing.dll "%LAN_DIR%JoinClient\Launcher.cs" "%LAN_DIR%JoinClient\JoinErangelLan.cs" "%LAN_DIR%JoinClient\LanSessionServer.cs" "%LAN_DIR%JoinClient\LocalGameBridge.cs" "%LAN_DIR%LanNetworkPolicy.cs"
if errorlevel 1 goto failed

:run
"%LAN_APP%" %*
set "LAN_EXIT=%ERRORLEVEL%"
if not "%LAN_EXIT%"=="0" pause
exit /b %LAN_EXIT%

:nocompiler
echo Join-Erangel.exe is missing and there is no C# compiler here.
echo Under Wine run ./build-join.sh on the Linux side first.
:failed
pause
exit /b 1
