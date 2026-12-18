# Builds the Release configuration and packs a portable release zip for RecompLauncher and players.
#
# Usage: scripts\package-release.ps1 [-Version 0.1.0] [-SkipBuild]
#
# Output: out\release\FablePubRecomp-v<version>-Windows-x64.zip and a .sha256 next to it.
# The zip holds the program and its DLLs at the top, with recomplauncher.json next to the program
# (RecompLauncher reads it only from the release), the README and the third-party licences.
# It never holds game files, debug files (.pdb, .lib) or anything the game writes (user, logs,
# cache, recompdata).
param(
    [string]$Version = '',
    [switch]$SkipBuild
)
$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent $PSScriptRoot
# version.txt, never VERSION: the project root is on the compiler's include path, and on Windows
# `#include <version>` would pick up a file named VERSION.
if (-not $Version) { $Version = (Get-Content (Join-Path $root 'version.txt') -TotalCount 1).Trim() }
if ($Version -notmatch '^\d+\.\d+\.\d+([-.][0-9A-Za-z.]+)?$') { throw "Version '$Version' is not like 1.2.3" }

if (-not $SkipBuild) {
    # The player build: no testing hooks (scripted input, the fixed random seed, fscommand logging).
    # 2>&1 inside cmd: vcvars64 writes a harmless "vswhere.exe is not recognized" to stderr, which
    # Windows PowerShell 5.1 would turn into a terminating error under $ErrorActionPreference Stop.
    # The exit code below still decides whether the build worked.
    & cmd /c "`"$root\scripts\build-game.cmd`" Release player 2>&1"
    if ($LASTEXITCODE -ne 0) { throw "Release build failed ($LASTEXITCODE)" }
}

$build = Join-Path $root 'out\build\win-amd64-player\Release'
if (-not (Test-Path (Join-Path $build 'fablepub.exe'))) { throw "No Release build in $build" }

$name = "FablePubRecomp-v$Version-Windows-x64"
$outDir = Join-Path $root 'out\release'
$stage = Join-Path $outDir $name
if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
New-Item -ItemType Directory -Force $stage | Out-Null

# Program and runtime libraries.
Get-ChildItem $build -File | Where-Object { $_.Extension -in '.exe', '.dll' } |
    ForEach-Object { Copy-Item $_.FullName $stage }

# Release metadata and documents.
Copy-Item (Join-Path $root 'recomplauncher.json') $stage
Copy-Item (Join-Path $root 'README.md') $stage
$licenses = Join-Path $stage 'licenses'
New-Item -ItemType Directory -Force $licenses | Out-Null
Copy-Item (Join-Path $root 'LICENSE') (Join-Path $licenses 'FablePubRecomp-MIT.txt')
Copy-Item (Join-Path $root 'third_party\rexglue-sdk\LICENSE') (Join-Path $licenses 'ReXGlue-SDK.txt')
Copy-Item (Join-Path $root 'third_party\rexglue-sdk\thirdparty\sdl3\LICENSE.txt') (Join-Path $licenses 'SDL3.txt')

# Guard: nothing from the game or from a play session may be in the release.
$forbidden = Get-ChildItem $stage -Recurse -File | Where-Object {
    $_.Extension -in '.xex', '.swf', '.xzp', '.xwb', '.xsb', '.xgs', '.dds', '.pdb', '.lib' -or
    $_.FullName -match '\\(user|logs|cache|recompdata)\\'
}
if ($forbidden) { throw "Refusing to pack: $($forbidden.FullName -join ', ')" }

$zip = Join-Path $outDir "$name.zip"
if (Test-Path $zip) { Remove-Item $zip -Force }
# Not Compress-Archive: Windows PowerShell 5.1 writes "\" into entry names, which the zip format
# doesn't allow and which some extractors keep as part of a file name. Entries use "/".
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$archive = [IO.Compression.ZipFile]::Open($zip, [IO.Compression.ZipArchiveMode]::Create)
try {
    Get-ChildItem $stage -Recurse -File | ForEach-Object {
        $entry = $_.FullName.Substring($stage.Length + 1).Replace('\', '/')
        [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $_.FullName, $entry,
            [IO.Compression.CompressionLevel]::Optimal)
    }
} finally {
    $archive.Dispose()
}
$hash = (Get-FileHash $zip -Algorithm SHA256).Hash.ToLowerInvariant()
Set-Content -Path "$zip.sha256" -Value "$hash  $name.zip" -Encoding ascii -NoNewline

"Packed $zip"
"  {0:N1} MB, SHA-256 {1}" -f ((Get-Item $zip).Length / 1MB), $hash
