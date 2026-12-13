# Build the LAN server only; this script never starts a match.
$ErrorActionPreference='Stop'
$root=$PSScriptRoot
$env:TEMP=Join-Path $root 'build-temp';$env:TMP=$env:TEMP
New-Item -ItemType Directory -Force -Path $env:TEMP|Out-Null
$bin=Join-Path $root 'bin'
$staging=$env:LITE_BUILD_STAGING -eq '1'
if($staging){$bin=Join-Path $root 'bin-staging'}
$obj=Join-Path $root 'build'
New-Item -ItemType Directory -Force -Path $bin,$obj | Out-Null
$vswhere=Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if(!(Test-Path $vswhere)){throw 'Visual Studio C++ build tools are required.'}
$vs=& $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if(!$vs){throw 'Visual Studio C++ x64 tools not found.'}
$vcvars=Join-Path $vs 'VC\Auxiliary\Build\vcvarsall.bat'
$files=@('native\TrainingMain.cpp','native\src\core\Log.cpp','native\src\game\MatchHost.cpp','native\src\game\BattleRoyaleRound.cpp','native\src\game\LoginFlow.cpp','native\src\game\Replication.cpp','native\src\net\UdpServer.cpp','native\src\net\StatelessConnect.cpp','native\src\net\UeBitStream.cpp','native\src\net\UeNetConnection.cpp')
$response=@('/nologo','/O2','/MT','/W4','/EHsc','/std:c++17','/utf-8',('/I"'+(Join-Path $root 'native\src')+'"'),('/Fe:"'+(Join-Path $bin 'Erangel-LAN-Server.exe')+'"'))
# The server is cross-platform through header-only boost (asio/uuid/endian/predef). MSVC finds
# it through BOOST_ROOT, a vcpkg installation, or the copy inside the source tree; all three
# only ever need the headers, no compiled boost library is linked.
$boostRoots=@()
if($env:BOOST_ROOT){$boostRoots+=$env:BOOST_ROOT}
$boostRoots+=@((Join-Path $root 'external\boost'),(Join-Path $root 'deps\boost'))
if(Test-Path "${env:VCPKG_INSTALLATION_ROOT}\include"){$boostRoots+=${env:VCPKG_INSTALLATION_ROOT}}
$boostInclude=$null
foreach($candidate in $boostRoots){
    $include=Join-Path $candidate 'include'
    if((Test-Path (Join-Path $include 'boost\version.hpp'))){$boostInclude=$include;break}
}
if(!$boostInclude -and -not (Test-Path 'C:\local\boost\include\boost\version.hpp' -ErrorAction SilentlyContinue)){
    # Fall back to the system copy the Windows SDKs sometimes carry.
    $found=Get-ChildItem -Path 'C:\local','C:\boost','C:\Program Files\boost' -Filter 'version.hpp' -Recurse -ErrorAction SilentlyContinue |
        Where-Object FullName -match 'boost\\version.hpp' | Select-Object -First 1
    if($found){$boostInclude=Split-Path (Split-Path $found.FullName -Parent) -Parent}
}
if($boostInclude){$response+=('/I"'+$boostInclude+'"')}
else{Write-Warning 'No boost headers found (set BOOST_ROOT or use CMake with vcpkg); compiling with MSVC default include paths.'}
foreach($file in $files){$response+='"'+(Join-Path $root $file)+'"'}
$response+=@('/link','ws2_32.lib','advapi32.lib','bcrypt.lib')
$rsp=Join-Path $obj 'native.rsp'
[IO.File]::WriteAllLines($rsp,$response,[Text.Encoding]::Default)
$batch=Join-Path $obj 'compile-native.cmd'
$commands=@('@echo off',('call "'+$vcvars+'" x64 >nul'),'if errorlevel 1 exit /b 1',('cd /d "'+$obj+'"'),('cl @"'+$rsp+'"'),'exit /b %errorlevel%')
[IO.File]::WriteAllLines($batch,$commands,[Text.Encoding]::Default)
& $env:ComSpec /d /c $batch
$nativeExit=$LASTEXITCODE
foreach($name in @('TrainingMain.obj','Log.obj','MatchHost.obj','BattleRoyaleRound.obj','LoginFlow.obj','Replication.obj','UdpServer.obj','StatelessConnect.obj','UeBitStream.obj','UeNetConnection.obj')){
    $temporaryObject=Join-Path $obj $name
    if(Test-Path -LiteralPath $temporaryObject -PathType Leaf){Remove-Item -LiteralPath $temporaryObject}
}
foreach($temporaryFile in @($rsp,$batch)){
    if(Test-Path -LiteralPath $temporaryFile -PathType Leaf){Remove-Item -LiteralPath $temporaryFile}
}
if($nativeExit -ne 0){throw 'Native C++ worker compilation failed.'}
Write-Host 'Native worker build completed.'
