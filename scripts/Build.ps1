[CmdletBinding(DefaultParameterSetName='Msix')]
param(
    [ValidateSet('Debug','Release')][string] $Configuration = 'Release',
    [Parameter(ParameterSetName='Tests')][switch] $DesktopTests,
    [Parameter(ParameterSetName='Standalone')][string] $StandaloneOutput
)

$ErrorActionPreference = 'Stop'
$projectRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$locator = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Microsoft Visual Studio\Installer\vswhere.exe'
$vsRoot = & $locator -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vsRoot) { throw 'Install Visual Studio with MSVC v143 and the Windows 11 SDK 10.0.22621.0.' }
$builder = Join-Path $vsRoot 'MSBuild\Current\Bin\amd64\MSBuild.exe'
$target = if ($DesktopTests -or $StandaloneOutput) { 'app\HandsFreeAlbum.vcxproj' } else { 'HandsFreeAlbum.sln' }
$properties = @("/p:AlbumDesktopTests=$($DesktopTests.IsPresent)", "/p:GenerateAppxPackageOnBuild=$(!$DesktopTests -and !$StandaloneOutput)")
if ($StandaloneOutput) {
    $outputPath = [IO.Path]::GetFullPath($StandaloneOutput)
    $properties += '/p:AlbumStandalone=true', '/p:WindowsPackageType=None', '/p:AppxPackage=false', "/p:OutDir=$outputPath/"
}
& $builder (Join-Path $projectRoot $target) /restore /m "/p:Configuration=$Configuration" /p:Platform=x64 @properties /nologo /v:minimal
if ($LASTEXITCODE) { exit $LASTEXITCODE }
