# Renders docs/brand/banner.html to docs/brand/banner.png (2560x800, for a sharp README banner on
# high-DPI screens) with Microsoft Edge in headless mode. The page loads its fonts from Google Fonts,
# so this needs a network connection.
#
# The banner shows the game's circle logo (Logo.png from the game's FablePub.xzp). It is game
# artwork, so it is not in the repository: pass your extracted copy with -Logo (the default is
# where the project's tools extract the XZP), and it is copied here as pubgames-logo.png, which
# .gitignore keeps out of commits.
#
# Usage: docs\brand\render-banner.ps1 [-Logo <path to Logo.png>]
param(
    [string]$Logo = (Join-Path $env:LOCALAPPDATA 'fablepub-recomp\xzp\Logo.png')
)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
if (-not (Test-Path $Logo)) { throw "The game's logo was not found at $Logo (pass -Logo)." }
Copy-Item $Logo (Join-Path $here 'pubgames-logo.png') -Force
$edge = @(
    "${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe",
    "$env:ProgramFiles\Microsoft\Edge\Application\msedge.exe"
) | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $edge) { throw 'Microsoft Edge was not found.' }

$html = (Resolve-Path (Join-Path $here 'banner.html')).Path
$out = Join-Path $here 'banner.png'
$userData = Join-Path $env:TEMP 'fablepub-banner-edge'
if (Test-Path $out) { Remove-Item $out }
# Start-Process: Edge writes harmless noise to stderr, which Windows PowerShell treats as an error.
$args = @('--headless=new', '--disable-gpu', '--hide-scrollbars', '--no-first-run',
          "`"--user-data-dir=$userData`"", '--window-size=1280,400', '--force-device-scale-factor=2',
          '--virtual-time-budget=8000', "`"--screenshot=$out`"", ([Uri]$html).AbsoluteUri)
Start-Process -FilePath $edge -ArgumentList $args -Wait -WindowStyle Hidden `
    -RedirectStandardError (Join-Path $env:TEMP 'fablepub-banner-edge.log')
if (-not (Test-Path $out)) { throw "Edge did not write $out" }
Get-Item $out | Select-Object FullName, Length
