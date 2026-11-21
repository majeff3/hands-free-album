[CmdletBinding()]
param([Parameter(Mandatory)][string] $Package)

$ErrorActionPreference = 'Stop'
$projectRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$archive = (Resolve-Path -LiteralPath $Package).Path
$fingerprint = (Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash
$layout = Join-Path $projectRoot "build\installed\$fingerprint"
$manifest = Join-Path $layout 'AppxManifest.xml'
$unpacked = Join-Path $projectRoot "build\installed\$fingerprint.ready"
$sdk = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Windows Kits\10\bin\10.0.22621.0\x64\makeappx.exe'
if (!(Test-Path -LiteralPath $unpacked)) {
    & $sdk unpack /p $archive /d $layout /o | Out-Null
    if ($LASTEXITCODE) { throw "MakeAppx failed ($LASTEXITCODE)" }
    Set-Content -LiteralPath $unpacked -Value $fingerprint
}
[xml] $info = Get-Content -Raw -Encoding utf8 -LiteralPath $manifest
if ($info.Package.Identity.Name -ne 'HandsFreeAlbum.Desktop' -or $info.Package.Identity.Publisher -ne 'CN=HandsFreeAlbum') {
    throw 'Expected a Hands-Free Album development package.'
}
$installed = Get-AppxPackage -Name 'HandsFreeAlbum.Desktop'
if ($installed -and $installed.Publisher -ne 'CN=HandsFreeAlbum') {
    throw 'An app with a different publisher already uses this name.'
}
Add-AppxPackage -Register $manifest
Get-AppxPackage -Name 'HandsFreeAlbum.Desktop' | Select-Object PackageFullName, InstallLocation
