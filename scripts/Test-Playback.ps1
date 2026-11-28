[CmdletBinding()]
param([Parameter(Mandatory)][string]$Data, [Parameter(Mandatory)][string]$OutputDirectory,
      [ValidateSet(500,2500,30000)][int[]]$DurationMs=@(30000,2500,500),
      [string]$Fixture, [string]$Executable)
$ErrorActionPreference='Stop'
$repo=(Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$exe=Join-Path $repo 'build\desktop-tests\x64\Release\HandsFreeAlbum.exe'
if ($Executable) { $exe=(Resolve-Path -LiteralPath $Executable).Path }
$output=(New-Item -ItemType Directory -Path $OutputDirectory -Force).FullName
if ($Fixture) {
    $file=Join-Path $output 'result.txt'
    if (Test-Path -LiteralPath $file) { throw 'Choose a fresh output directory.' }
    $start=New-Object System.Diagnostics.ProcessStartInfo
    $start.FileName=$exe
    $start.WorkingDirectory=Split-Path $exe
    $start.UseShellExecute=$false
    $start.WindowStyle=[System.Diagnostics.ProcessWindowStyle]::Hidden
    $start.EnvironmentVariables['HFA_UI_DATA']=(New-Item -ItemType Directory -Force -Path $Data).FullName
    $start.EnvironmentVariables['HFA_UI_CASES']=(Resolve-Path -LiteralPath $Fixture).Path
    $start.EnvironmentVariables['HFA_UI_RESULT']=$file
    $process=[System.Diagnostics.Process]::Start($start)
    if (!$process.WaitForExit(180000)) { $process.Kill(); throw 'Playback desktop cases timed out.' }
    if ($process.ExitCode -ne 0 -or !(Test-Path -LiteralPath $file)) {throw "Desktop cases failed to complete (exit $($process.ExitCode))."}
    $result=[string](Get-Content -LiteralPath $file -Raw)
    if ($result.Trim() -cne 'PASS desktop playback cases') { throw "Incomplete desktop cases. $result" }
    Write-Output $result
    return
}
foreach ($duration in $DurationMs) {
    $file=Join-Path $output "play-$duration.csv"
    if (Test-Path -LiteralPath $file) { throw "Choose a fresh result path for $file" }
    $start=New-Object System.Diagnostics.ProcessStartInfo
    $start.FileName=$exe
    $start.WorkingDirectory=Split-Path $exe
    $start.UseShellExecute=$false
    $start.WindowStyle=[System.Diagnostics.ProcessWindowStyle]::Hidden
    $start.EnvironmentVariables['HFA_UI_DATA']=(Resolve-Path -LiteralPath $Data).Path
    $start.EnvironmentVariables['HFA_UI_RESULT']=$file
    $start.EnvironmentVariables['HFA_UI_PLAY_MS']=[string]$duration
    $process=[System.Diagnostics.Process]::Start($start)
    if (!$process.WaitForExit(21*$duration+80000)) { $process.Kill(); throw "Playback timed out at $duration ms" }
    if ($process.ExitCode -ne 0 -or !(Test-Path -LiteralPath $file) -or (Select-String -LiteralPath $file -Pattern '^ERROR')) {
        if (Test-Path -LiteralPath $file) { Get-Content -LiteralPath $file }
        throw "Playback did not complete at $duration ms"
    }
    $events=@(Import-Csv -LiteralPath $file)
    if ($events.Count -ne 42) { throw 'Expected 21 displayed images and 21 timer events' }
    $delays=for ($i=0; $i -lt 21; $i++) {
        $shown=$events[2*$i]
        $due=$events[2*$i+1]
        $expectedEvent=if ($i -eq 20) { 'held' } else { 'expired' }
        if ($shown.event -ne 'shown' -or $shown.file -ne ('P{0:D3}.jpg' -f (21-$i)) -or
            $due.file -ne $shown.file -or $due.event -ne $expectedEvent) { throw 'Incorrect playback sequence' }
        $startMs=[decimal]::Parse($shown.ms,[cultureinfo]::InvariantCulture)
        $dueMs=[decimal]::Parse($due.ms,[cultureinfo]::InvariantCulture)
        if ($dueMs-$startMs -lt $duration) { throw "Early timer for $($shown.file) at $duration ms" }
        if ($i -lt 20) {
            $nextMs=[decimal]::Parse($events[2*$i+2].ms,[cultureinfo]::InvariantCulture)
            if ($nextMs -lt $dueMs) { throw 'Next image shown before its predecessor expired' }
            $nextMs-$startMs-$duration
        }
    }
    $p95=($delays | Sort-Object)[18]
    Write-Output "$duration ms, 20 consecutive changes, P95 extra $p95 ms, last image held until stop"
    if ($p95 -gt 150) { throw 'Playback exceeded its P95 budget' }
}
