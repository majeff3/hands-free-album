[CmdletBinding()]
param([Parameter(Mandatory)][string]$Data, [Parameter(Mandatory)][string]$OutputDirectory,
      [ValidateRange(1,30)][int]$Rounds=30, [ValidateRange(0,3)][int]$Sort=0, [string]$Executable)

$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$exe = Join-Path $repo 'build\desktop-tests\x64\Release\HandsFreeAlbum.exe'
if ($Executable) { $exe=(Resolve-Path -LiteralPath $Executable).Path }
if (!(Test-Path -LiteralPath $exe)) { throw 'Run Build.ps1 -DesktopTests first.' }
$dataPath = (Resolve-Path -LiteralPath $Data).Path
if (!(Test-Path -LiteralPath (Join-Path $dataPath 'settings.json'))) { throw 'Prepare a performance catalog using NativeTests.exe --build-perf.' }
$output = (New-Item -ItemType Directory -Force -Path $OutputDirectory).FullName
$samples = @()
for ($i=0; $i -le $Rounds; $i++) {
    $result = Join-Path $output ("sample-{0:d2}.csv" -f $i)
    $start = New-Object System.Diagnostics.ProcessStartInfo
    $start.FileName=$exe
    $start.WorkingDirectory=(Split-Path $exe)
    $start.UseShellExecute=$false
    $start.WindowStyle=[System.Diagnostics.ProcessWindowStyle]::Hidden
    $start.EnvironmentVariables['HFA_UI_DATA']=$dataPath
    $start.EnvironmentVariables['HFA_UI_SORT']=[string]$Sort
    $round=[string][Math]::Max(1,$i)
    $start.EnvironmentVariables['HFA_UI_ROUND']=$round
    $start.EnvironmentVariables['HFA_UI_RESULT']=$result
    if (Test-Path -LiteralPath $result) { throw "Choose a fresh output directory. $result already exists." }
    $process=[System.Diagnostics.Process]::Start($start)
    if (!$process.WaitForExit(90000)) { $process.Kill(); throw "Desktop test $i timed out." }
    if ($process.ExitCode -ne 0 -or !(Test-Path -LiteralPath $result)) { throw "Desktop test $i failed to complete (exit $($process.ExitCode))." }
    if (Select-String -LiteralPath $result -Pattern '^ERROR') { throw (Get-Content -LiteralPath $result -Raw) }
    $rows=@(Import-Csv -LiteralPath $result)
    if ($rows.Count -ne 1 -or $rows[0].round -cne $round) { throw "Expected one complete row for round $round in $result." }
    $sample=$rows[0]
    foreach ($name in 'covers_ms','list_ms','photo_ms') {
        $elapsed=[decimal]::Parse($sample.$name,[cultureinfo]::InvariantCulture)
        if ($elapsed -lt 0) { throw "Invalid $name in $result." }
    }
    foreach ($name in 'start_dirs','start_files','photo_dirs') {
        if ($sample.$name -cne '0') { throw "Unexpected $name in $result." }
    }
    if ([int]$sample.covers_dirs -gt 12 -or [int]$sample.covers_files -gt 12 -or
        [int]$sample.list_dirs -ne 1 -or [int]$sample.page_size -lt 1 -or [int]$sample.list_files -gt [int]$sample.page_size) { throw "Unexpected cover or album I/O in $result." }
    if ($i -gt 0 -and ($sample.covers_dirs -ne '0' -or $sample.covers_files -ne '0')) { throw "Cached covers reopened the source in $result." }
    if ($sample.photo_files -cne '2') { throw "Expected the displayed photo and one preloaded successor in $result." }
    if ($i -gt 0) { $samples += $sample }
}
$samples | Export-Csv -NoTypeInformation -Encoding utf8 (Join-Path $output 'samples.csv')
foreach ($name in 'covers_ms','list_ms','photo_ms') {
    $values = @($samples | ForEach-Object { [double]::Parse($_.$name,[cultureinfo]::InvariantCulture) } | Sort-Object)
    $p95 = $values[[int][Math]::Ceiling(.95*$values.Count)-1]
    Write-Output "$name P95 $p95 ms ($($values.Count) samples)"
    if ($p95 -gt @{covers_ms=300;list_ms=100;photo_ms=350}[$name]) { throw "$name exceeded its P95 budget." }
}
