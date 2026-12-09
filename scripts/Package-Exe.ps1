[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$release = (New-Item -ItemType Directory -Force -Path (Join-Path $repo 'build\release')).FullName
$toolsDirectory = (New-Item -ItemType Directory -Force -Path (Join-Path $repo 'build\packaging-tools')).FullName
$work = (New-Item -ItemType Directory -Path (Join-Path $release ([guid]::NewGuid().ToString('N')))).FullName
$version = ([xml](Get-Content -Raw -LiteralPath (Join-Path $repo 'app\Package.appxmanifest'))).Package.Identity.Version
$finished = Join-Path $release "HandsFreeAlbum-$version-x64.exe"

try {
    $archive = Join-Path $toolsDirectory 'nsis-3.12.zip'
    $expected = '56581f90db321581c5381193d796fffcf2d24b2f8fed2160a6c6a3baa67f2c4f'
    if (!(Test-Path -LiteralPath $archive)) {
        $download = Join-Path $work 'nsis-3.12.zip'
        Invoke-WebRequest -UseBasicParsing -Uri 'https://downloads.sourceforge.net/project/nsis/NSIS%203/3.12/nsis-3.12.zip' -OutFile $download
        if ((Get-FileHash -LiteralPath $download).Hash -ne $expected) { throw 'Downloaded NSIS archive checksum mismatch.' }
        try { [IO.File]::Move($download, $archive) }
        catch [IO.IOException] { if (!(Test-Path -LiteralPath $archive)) { throw } }
    }
    if ((Get-FileHash -LiteralPath $archive).Hash -ne $expected) { throw "NSIS archive checksum mismatch: $archive" }
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    [IO.Compression.ZipFile]::ExtractToDirectory($archive, $work)

    $compiled = Join-Path $work 'compiled'
    & (Join-Path $PSScriptRoot 'Build.ps1') -Configuration Release -StandaloneOutput $compiled
    if ($LASTEXITCODE) { throw "Native Release build failed ($LASTEXITCODE)." }

    $payload = (New-Item -ItemType Directory -Path (Join-Path $work 'payload')).FullName
    $extensions = '.exe','.dll','.xbf','.pri','.png','.mui','.json','.winmd','.html','.manifest'
    $identity = [Text.StringBuilder]::new()
    $files = Get-ChildItem -LiteralPath $compiled -Recurse -File | Where-Object { $_.Extension -in $extensions -or $_.Name -eq 'ThirdPartyNotices.txt' } | Sort-Object FullName
    foreach ($file in $files) {
        $relative = $file.FullName.Substring($compiled.Length + 1)
        $destination = Join-Path $payload $relative
        [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($destination))
        [IO.File]::Copy($file.FullName, $destination)
        $digest = (Get-FileHash -LiteralPath $destination).Hash
        [void]$identity.AppendLine("$digest $relative")
    }
    foreach ($name in 'HandsFreeAlbum.exe','ThirdPartyNotices.txt','Microsoft.UI.Xaml.dll','Microsoft.WindowsAppRuntime.dll','resources.pri','App.xbf','MainWindow.xbf','msvcp140.dll','msvcp140_atomic_wait.dll','vcruntime140.dll','vcruntime140_1.dll') {
        if (!(Test-Path -LiteralPath (Join-Path $payload $name) -PathType Leaf)) { throw "Missing runtime file: $name" }
    }
    $sha = [Security.Cryptography.SHA256]::Create()
    try { $hash = $sha.ComputeHash([Text.Encoding]::UTF8.GetBytes($identity.ToString())) }
    finally { $sha.Dispose() }
    $payloadId = [BitConverter]::ToString($hash, 0, 16).Replace('-', '').ToLowerInvariant()

    $bundle = Join-Path $work 'album.exe'
    $compiler = Join-Path $work 'nsis-3.12\makensis.exe'
    & $compiler /V2 /INPUTCHARSET UTF8 "/DVERSION=$version" "/DPAYLOAD_ID=$payloadId" "/DPAYLOAD=$payload" "/DBUNDLE=$bundle" (Join-Path $PSScriptRoot 'HandsFreeAlbum.nsi')
    if ($LASTEXITCODE -or !(Test-Path -LiteralPath $bundle -PathType Leaf)) { throw "EXE packaging failed ($LASTEXITCODE)." }
    if ([IO.File]::Exists($finished)) {
        [IO.File]::Replace($bundle, $finished, [System.Management.Automation.Language.NullString]::Value)
    } else {
        [IO.File]::Move($bundle, $finished)
    }
    Write-Output "$finished ($((Get-Item -LiteralPath $finished).Length) bytes)"
    Write-Output "SHA-256 $((Get-FileHash -LiteralPath $finished).Hash)"
    Write-Output "Runtime $version-x64-$payloadId"
} finally {
    $scratch = Get-Item -LiteralPath $work
    if ($scratch.Parent.FullName -eq $release -and $scratch.Name -match '^[a-f0-9]{32}$' -and !($scratch.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        Remove-Item -LiteralPath $scratch.FullName -Recurse -Force
    }
}
