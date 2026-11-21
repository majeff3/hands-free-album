[CmdletBinding()]
param([ValidateSet('Debug','Release')][string] $Configuration = 'Release')

$ErrorActionPreference = 'Stop'
$projectRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$locator = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Microsoft Visual Studio\Installer\vswhere.exe'
$vsRoot = & $locator -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vsRoot) { throw 'Install Visual Studio with MSVC v143 and the Windows 11 SDK 10.0.22621.0.' }
$builder = Join-Path $vsRoot 'MSBuild\Current\Bin\amd64\MSBuild.exe'
& $builder (Join-Path $projectRoot 'HandsFreeAlbum.sln') /restore /m "/p:Configuration=$Configuration" /p:Platform=x64 /p:GenerateAppxPackageOnBuild=true /nologo
if ($LASTEXITCODE) { exit $LASTEXITCODE }
