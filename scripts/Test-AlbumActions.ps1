[CmdletBinding()]
param()
$ErrorActionPreference='Stop'
$repo=(Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$exe=Join-Path $repo 'build\desktop-tests\x64\Release\HandsFreeAlbum.exe'
if (!(Test-Path -LiteralPath $exe)) { throw 'Build with scripts/Build.ps1 -DesktopTests first.' }
$work=(New-Item -ItemType Directory -Path (Join-Path $repo ('build\qa\albums-'+[guid]::NewGuid().ToString('N')))).FullName
Write-Output "Fixture $work"
$start=[Diagnostics.ProcessStartInfo]::new($exe)
$start.UseShellExecute=$false
$start.WindowStyle=[Diagnostics.ProcessWindowStyle]::Hidden
$start.WorkingDirectory=Split-Path $exe
$start.EnvironmentVariables['HFA_UI_DATA']=(New-Item -ItemType Directory -Path (Join-Path $work 'data')).FullName
$start.EnvironmentVariables['HFA_UI_RECYCLE']=Join-Path $repo 'app\Assets\Album150.png'
$start.EnvironmentVariables['HFA_UI_RESULT']=Join-Path $work 'result.txt'
$process=[Diagnostics.Process]::Start($start)
if (!$process.WaitForExit(90000)) {
    [void]$process.CloseMainWindow()
    throw 'Album tests timed out'
}
$rows=Get-Content -LiteralPath (Join-Path $work 'result.txt')
Write-Output $rows
if ($process.ExitCode -or @($rows -like 'PASS *').Count -ne 9 -or ($rows -like 'ERROR *') -or ($rows -like 'FAIL *')) {
    throw "Album tests failed (exit $($process.ExitCode))"
}
