#!/bin/sh
# Build Join-Erangel.exe on Linux (needs mono's mcs). Rerun after updating the repo.
set -eu
cd "$(dirname "$0")"
mcs -nologo -sdk:4.5 -platform:x64 -target:exe -out:Join-Erangel.exe \
    -r:System.Core.dll -r:System.Web.Extensions.dll \
    -r:System.Windows.Forms.dll -r:System.Drawing.dll \
    JoinClient/Launcher.cs JoinClient/JoinErangelLan.cs JoinClient/LanSessionServer.cs \
    JoinClient/LocalGameBridge.cs LanNetworkPolicy.cs
