param([string]$GamePath, [string]$ServerAddress)
$ErrorActionPreference = 'Stop'
$port = [int](Get-Content -LiteralPath (Join-Path $PSScriptRoot 'lan-port.txt') -Raw).Trim()
$profileRoot = $env:LITE_DM_TEST_JOIN_PROFILE
if (!$profileRoot) { $profileRoot = $env:LOCALAPPDATA }
$state = Join-Path $profileRoot 'OGBG-Erangel-LAN'
[void][IO.Directory]::CreateDirectory($state)

if (!$ServerAddress) {
    [Console]::Write('Host IPv4 or IPv4:port (Enter = 127.0.0.1 for this computer): ')
    $ServerAddress = [Console]::ReadLine()
    if ($null -eq $ServerAddress) { exit 1 }
    $ServerAddress = $ServerAddress.Trim()
    if (!$ServerAddress) { $ServerAddress = '127.0.0.1' }
}

$addressError = 'Enter a host IPv4 address such as 192.168.1.100 or 192.168.1.100:9001.'
if ($ServerAddress.Trim() -notmatch '\A(?<ip>(?:[0-9]{1,3}\.){3}[0-9]{1,3})(?::(?<port>[0-9]{1,5}))?\z') {
    throw $addressError
}
$ip = $Matches['ip']
if ($Matches['port']) { $port = [int]$Matches['port'] }
$address = $null
if (![Net.IPAddress]::TryParse($ip, [ref]$address) -or $address.Equals([Net.IPAddress]::Any) -or
    $port -lt 1 -or $port -gt 65535) {
    throw $addressError
}

$saved = Join-Path $state 'game-path.txt'
$gameFile = 'PUBGLite-Win64-Shipping.exe'
if (!$GamePath) {
    foreach ($directory in @($PSScriptRoot, (Split-Path -Parent $PSScriptRoot))) {
        if (!$directory) { continue }
        $nearbyGame = Join-Path $directory $gameFile
        if (Test-Path -LiteralPath $nearbyGame -PathType Leaf) {
            $GamePath = $nearbyGame
            break
        }
    }
}
if (!$GamePath -and (Test-Path -LiteralPath $saved)) {
    $stored = [IO.File]::ReadAllText($saved).Trim()
    if ($stored -and (Test-Path -LiteralPath $stored -PathType Leaf)) { $GamePath = $stored }
}
if (!$GamePath) {
    Add-Type -AssemblyName System.Windows.Forms
    $file = New-Object System.Windows.Forms.OpenFileDialog
    try {
        $file.Title = 'Select your installed PUBG Lite game executable'
        $file.Filter = "PUBG Lite ($gameFile)|$gameFile"
        if ($file.ShowDialog() -ne [Windows.Forms.DialogResult]::OK) { exit 0 }
        $GamePath = $file.FileName
    } finally { $file.Dispose() }
}
if (!(Test-Path -LiteralPath $GamePath -PathType Leaf) -or [IO.Path]::GetFileName($GamePath) -ne $gameFile) {
    throw "Select your installed $gameFile."
}
$GamePath = (Resolve-Path -LiteralPath $GamePath).Path
if (Get-Process -Name 'PUBGLite-Win64-Shipping' -ErrorAction SilentlyContinue | Where-Object Path -eq $GamePath) {
    throw 'Close the running game before joining the LAN game.'
}
[IO.File]::WriteAllText($saved, $GamePath)
& (Join-Path $PSScriptRoot 'JoinClient\Join.ps1') $GamePath ($address.ToString()) $port
exit $LASTEXITCODE
