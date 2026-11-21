[CmdletBinding()]
param([ValidateSet('Debug', 'Release')][string] $Configuration = 'Release')

$ErrorActionPreference = 'Stop'
$projectRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$runner = Join-Path $projectRoot "build\tests\$Configuration\NativeTests.exe"
if (!(Test-Path -LiteralPath $runner)) { throw 'Run scripts\Build.ps1 first.' }
$fixture = & python (Join-Path $projectRoot 'tests\fixtures.py') --parent (Join-Path $projectRoot 'build\qa')
if ($LASTEXITCODE -or !$fixture) { throw 'Fixture generation requires Python 3 and Pillow.' }
Write-Output "Fixture: $fixture"
& $runner $fixture
exit $LASTEXITCODE
