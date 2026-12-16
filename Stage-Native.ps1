param([string]$SunbirdHome = (Join-Path $env:LOCALAPPDATA 'DiscordPhoenix/sunbird'))

$ErrorActionPreference = 'Stop'
$sha256 = '6ec898c15820508fd88f8f25b36383da76ab0fbb60f0c3e1ee0242b14fa9f39d'
$dll = Join-Path $PSScriptRoot 'voice-color.dll'
if ((Get-FileHash -LiteralPath $dll -Algorithm SHA256).Hash -ne $sha256) {
    throw 'The DLL does not match the library pinned by the plugin.'
}
if (!(Test-Path -LiteralPath (Join-Path $SunbirdHome 'plugins') -PathType Container)) {
    throw 'Sunbird was not found. Pass its data directory with -SunbirdHome.'
}
$native = Join-Path $SunbirdHome 'native'
New-Item -ItemType Directory -Path $native -Force | Out-Null
Copy-Item -LiteralPath $dll -Destination (Join-Path $native "$sha256.dll")
Write-Output 'Native library staged. Import role-color-everywhere.js from Settings > Sunbird.'











