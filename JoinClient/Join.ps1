param([string]$GamePath, [string]$ServerAddress, [int]$Port)
$ErrorActionPreference = 'Stop'
$classes = 'JoinErangelLan.cs','LanSessionServer.cs','LocalGameBridge.cs' |
    ForEach-Object { Join-Path $PSScriptRoot $_ }
$classes += Join-Path (Split-Path -Parent $PSScriptRoot) 'LanNetworkPolicy.cs'
Add-Type -Path $classes -ReferencedAssemblies 'System.dll','System.Core.dll','System.Web.Extensions.dll','System.Windows.Forms.dll','System.Drawing.dll'
exit ([JoinErangelLan]::Run($PSScriptRoot, $GamePath, $ServerAddress, $Port))
