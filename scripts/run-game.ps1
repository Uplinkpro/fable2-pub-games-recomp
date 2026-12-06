# Runs the recompiled game for a fixed time and keeps its logs on a local drive.
#
# Usage: scripts\run-game.ps1 [-Config Debug] [-Seconds 60] [-LogLevel info] [-Name run]
#        [-InputScript '10:A,14:A'] [-Capture 30,40] [-GameRoot <path>] [-FromShare]
#        [-Extra @('--foo=bar')]
#
# By default the build output is mirrored to %LOCALAPPDATA%\fablepub-recomp\bin\<Config> (robocopy,
# only changed files) and run from there with a local copy of the game files. Running straight from
# the network share is 10-15x slower to boot and very variable, because Windows pages the 24 MB
# executable and its DLLs in over SMB. -FromShare runs the build folder and assets\ in place.
#
# -InputScript sets FABLEPUB_INPUT_SCRIPT: "seconds:BUTTON" presses delivered through the game's own
# input polling (needs the FABLEPUB_DIAG_HOOKS build option, on by default). Buttons: A B X Y LB RB
# LT RT UP DOWN LEFT RIGHT START BACK. Prefix "k." to send a keystroke only (XUI menus, avoids
# double presses) or "p." to hold the pad button only (the Flash games).
# -Capture takes full-frame screenshots at those seconds and builds a contact sheet
# (under %LOCALAPPDATA%\fablepub-recomp\shots). Logs go to %LOCALAPPDATA%\fablepub-recomp\logs.
param(
    [string]$Config = 'Debug',
    [int]$Seconds = 60,
    [string]$LogLevel = 'info',
    [string]$Name = 'run',
    [string]$InputScript = '',
    [int[]]$Capture = @(),
    [string]$GameRoot = '',
    [switch]$FromShare,
    [string[]]$Extra = @()
)

$root = Split-Path -Parent $PSScriptRoot
$work = Join-Path $env:LOCALAPPDATA 'fablepub-recomp'
$buildDir = Join-Path $root "out\build\win-amd64\$Config"

if ($FromShare) {
    $binDir = $buildDir
    if (-not $GameRoot) { $GameRoot = 'assets' }  # relative to the project root
} else {
    $binDir = Join-Path $work "bin\$Config"
    robocopy $buildDir $binDir /MIR /XD user logs /NFL /NDL /NJH /NJS /NP | Out-Null
    if ($LASTEXITCODE -ge 8) { throw "robocopy of $buildDir failed with code $LASTEXITCODE" }
    $global:LASTEXITCODE = 0
    if (-not $GameRoot) {
        $GameRoot = Join-Path $work 'assets'
        if (-not (Test-Path (Join-Path $GameRoot 'default.xex'))) {
            robocopy (Join-Path $root 'assets') $GameRoot /MIR /NFL /NDL /NJH /NJS /NP | Out-Null
            if ($LASTEXITCODE -ge 8) { throw "robocopy of assets failed with code $LASTEXITCODE" }
            $global:LASTEXITCODE = 0
        }
    }
}
$exe = Join-Path $binDir 'fablepub.exe'

$logDir = Join-Path $work 'logs'
New-Item -ItemType Directory -Force $logDir | Out-Null
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$log = Join-Path $logDir "$Name-$stamp.log"
$out = Join-Path $logDir "$Name-$stamp.stdout.log"
$err = Join-Path $logDir "$Name-$stamp.stderr.log"

# Start-Process does not quote arguments, so paths passed to the game must not contain spaces.
foreach ($p in $log, $GameRoot) { if ($p -match '\s') { throw "path contains spaces: $p" } }
$gameArgs = @("--game_data_root=$GameRoot", "--log.level=$LogLevel", "--log.file_name=$log") + $Extra
if ($InputScript) { $env:FABLEPUB_INPUT_SCRIPT = $InputScript }
try {
    $proc = Start-Process -FilePath $exe -ArgumentList $gameArgs -WorkingDirectory $root `
        -RedirectStandardOutput $out -RedirectStandardError $err -PassThru
} finally {
    Remove-Item Env:FABLEPUB_INPUT_SCRIPT -ErrorAction SilentlyContinue
}

$shotDir = Join-Path $work 'shots'
if ($Capture) {
    & (Join-Path $root 'tools\capture-window.ps1') -ProcessId $proc.Id -OutDir $shotDir -At $Capture `
        -Prefix "$Name-$stamp" | Out-Null
}
$elapsed = ((Get-Date) - $proc.StartTime).TotalSeconds
if (-not $proc.WaitForExit([int][Math]::Max(0, ($Seconds - $elapsed) * 1000))) {
    Stop-Process -Id $proc.Id -Force
    "stopped after ${Seconds}s"
} else {
    "exited with code $($proc.ExitCode)"
}
Start-Sleep -Milliseconds 500
$main = if ((Test-Path $log) -and (Get-Item $log).Length -gt 0) { $log } else { $out }
"log: $main"
if ($Capture) {
    $files = $Capture | ForEach-Object { Join-Path $shotDir ('{0}-{1}-{2:000}s.png' -f $Name, $stamp, $_) } |
        Where-Object { Test-Path $_ }
    if ($files) {
        & (Join-Path $root 'tools\contact-sheet.ps1') -Files $files -Columns 4 -Width 480 `
            -Out (Join-Path $shotDir "$Name-$stamp-sheet.png")
    }
}
