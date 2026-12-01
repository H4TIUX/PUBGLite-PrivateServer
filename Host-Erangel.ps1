$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$worker = Join-Path $root 'bin\Erangel-LAN-Server.exe'
$port = [int](Get-Content -LiteralPath (Join-Path $root 'lan-port.txt') -Raw).Trim()

if (!(Test-Path -LiteralPath $worker -PathType Leaf)) {
    throw 'Missing bin\Erangel-LAN-Server.exe. Extract the complete LAN package.'
}
if ([Net.NetworkInformation.IPGlobalProperties]::GetIPGlobalProperties().GetActiveUdpListeners().Port -contains $port) {
    throw "UDP $port is already in use."
}

$state = Join-Path $root 'State'
[void][IO.Directory]::CreateDirectory($state)
$lock = [IO.File]::Open((Join-Path $state 'lan-host.lock'), 'OpenOrCreate', 'ReadWrite', 'None')
$tickets = $null
try {
    Push-Location $root
    try {
        # Give the local worker the same gameplay defaults on every launch.
        Get-ChildItem Env: | Where-Object { $_.Name -match '^(LITE_CPP_|OGBG_|ERANGEL_LOCAL_TEST_)' } | ForEach-Object {
            [Environment]::SetEnvironmentVariable($_.Name, $null, 'Process')
        }
        $settings = & cmd.exe /d /c 'call "RuntimeAssets\Erangel\Common-Gameplay.cmd" >nul && set LITE_CPP_'
        if ($LASTEXITCODE -ne 0) { throw 'Could not load the Erangel gameplay settings.' }
    } finally {
        Pop-Location
    }
    foreach ($setting in $settings) {
        if ($setting -match '^(LITE_CPP_[A-Z0-9_]+)=(.*)$') {
            [Environment]::SetEnvironmentVariable($Matches[1], $Matches[2], 'Process')
        }
    }

    $env:LITE_CPP_NATIVE_AVATAR = '1'
    $env:LITE_CPP_MALE_OUTFIT = '1'
    $env:LITE_CPP_PERSPECTIVE = 'TPP'
    foreach ($name in @(
        'FFA_DAMAGE_PROBE', 'FFA_STRUCTURED_HITS', 'FFA_POINT_CONTEXT', 'FFA_DEATH_STATUS',
        'FFA_DEATH_MULTICAST', 'FFA_DEATH_VIEW', 'FFA_REMOTE_HEALTH', 'FFA_KILLFEED',
        'REMOTE_AVATAR', 'REMOTE_WEAPONS', 'REMOTE_EQUIPMENT', 'REMOTE_COMBAT', 'FRAGMENT_RECEIVE'
    )) {
        [Environment]::SetEnvironmentVariable('LITE_CPP_TEST_' + $name, '1', 'Process')
    }

    $key = New-Object byte[] 32
    $random = [Security.Cryptography.RandomNumberGenerator]::Create()
    try { $random.GetBytes($key) } finally { $random.Dispose() }
    $env:LITE_CPP_ERANGEL_ENTRY_KEY = [BitConverter]::ToString($key).Replace('-', '').ToLowerInvariant()
    $env:LITE_CPP_ERANGEL_REQUIRE_ENTRY_TICKET = '1'
    $env:LITE_CPP_ERANGEL_LATE_JOIN_CONFIG = Join-Path $root 'ErangelLateJoin.ini'

    Add-Type -Path (Join-Path $root 'LanNetworkPolicy.cs'), (Join-Path $root 'LanTickets.cs'), (Join-Path $root 'ErangelServerRunner.cs')
    $env:LITE_CPP_LAN_SUBNETS = [LanNetworkPolicy]::DiscoverLocalSubnets()
    $env:LITE_CPP_ERANGEL_MIN_HUMANS = '1'
    $env:LITE_CPP_ERANGEL_TEST_BOTS = '98'
    $env:LITE_CPP_PLAYER_WATCH_DISABLED = '1'
    $localPolicy = New-Object LanNetworkPolicy($env:LITE_CPP_LAN_SUBNETS)
    Write-Host ('LAN-only subnets: ' + $env:LITE_CPP_LAN_SUBNETS)
    $tickets = New-Object LanTickets($port, $env:LITE_CPP_ERANGEL_ENTRY_KEY, $env:LITE_CPP_LAN_SUBNETS)
    $stop = Join-Path $state 'lan-host-stop.request'
    [IO.File]::Delete($stop)
    $log = Join-Path $state ('lan-host-' + (Get-Date -Format 'yyyyMMdd-HHmmss-fff') + '.log')
    Write-Host "Erangel Solo LAN - port $port (UDP game, TCP entry)"
    Write-Host "On this computer enter 127.0.0.1:${port} in Join."
    Write-Host 'On another computer enter the address shown for the LAN adapter:'
    $adapters = @(Get-NetIPConfiguration | Where-Object {$_.NetAdapter.Status -eq 'Up' -and $_.IPv4Address})
    $physicalIndexes = @(Get-NetAdapter -Physical | Select-Object -ExpandProperty InterfaceIndex)
    $physicalLan = @($adapters | Where-Object { $_.InterfaceIndex -in $physicalIndexes })
    if ($physicalLan.Count) { $adapters = $physicalLan }
    $adapters | ForEach-Object {
        foreach ($ip in $_.IPv4Address) {
            if ($localPolicy.Allows([Net.IPAddress]::Parse($ip.IPAddress))) {
                Write-Host ('  {0}  {1}:{2}' -f $_.InterfaceAlias, $ip.IPAddress, $port)
            }
        }
    }
    Write-Host 'Keep this window open. Press Ctrl+C to stop the server.'
    Write-Host "Worker log: $log"
    exit ([ErangelLanServerRunner]::Run($worker, $root, '0.0.0.0', $port, $log, $stop, 0, $true))
} finally {
    if ($null -ne $tickets) { $tickets.Dispose() }
    $lock.Dispose()
}
