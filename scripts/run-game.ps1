# Runs the recompiled game for a fixed time and keeps its logs on a local drive.
#
# Usage: scripts\run-game.ps1 [-Config Debug] [-Seconds 60] [-LogLevel info] [-Name run]
#        [-InputScript '10:A,14:A'] [-Capture 30,40] [-GameRoot <path>] [-FromShare]
#        [-RealSave] [-KeepTestSave] [-FreshSave] [-Seed 1234] [-Fable2Saves <folder>]
#        [-Extra @('--foo=bar')]
#
# -Fable2Saves links a Fable II saves folder (fablepub.fable2_saves, docs\FABLE2_LINK.md). The game
# writes into it, so test on a copy.
#
# -Seed (0-32767) sets FABLEPUB_RANDOM_SEED: the Flash player's random generator starts from that
# number instead of the tick count, so deals, rolls and spins repeat (see src\diag_hooks.cpp).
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
# The script also takes mouse actions in layout coordinates (1280x720), played through the pointer
# layer: click@640x360 rclick mclick x1click x2click wheel@-1 drag@100x360>900x360.
# -Mouse posts real mouse messages to the game window instead (tools\post-mouse.ps1, positions as
# fractions of the window): '12:click@0.5x0.5,14:wheel@-1'.
# -Capture takes full-frame screenshots at those seconds (fractions allowed; -CaptureCrop x,y,w,h
# saves just that part, quick enough for bursts) and builds a contact sheet
# (under %LOCALAPPDATA%\fablepub-recomp\shots). Logs go to %LOCALAPPDATA%\fablepub-recomp\logs.
param(
    [string]$Config = 'Debug',
    [int]$Seconds = 60,
    [string]$LogLevel = 'info',
    [string]$Name = 'run',
    [string]$InputScript = '',
    [string]$Mouse = '',
    [double[]]$Capture = @(),
    [int[]]$CaptureCrop = @(),
    [string]$GameRoot = '',
    [switch]$FromShare,
    [switch]$RealSave,
    [switch]$KeepTestSave,
    [switch]$FreshSave,
    [int]$Seed = -1,
    [string]$Fable2Saves = '',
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
$gameArgs = @("--game_data_root=$GameRoot", "--log.level=$LogLevel", "--log.file_name=$log")
# A run plays on a copy of the player's saves (%APPDATA%\fablepub\user), taken fresh each run, so
# scripted bets, payments and unlocks never touch real progress. -KeepTestSave carries the copy over
# from the last run; -FreshSave starts with no saves at all (as a new player, for comparisons with
# Xenia); -RealSave plays on the real saves.
if (-not $RealSave) {
    $testUser = Join-Path $work 'test-user'
    $realUser = Join-Path $env:APPDATA 'fablepub\user'
    if (-not $KeepTestSave -or -not (Test-Path $testUser)) {
        if ((Test-Path $realUser) -and -not $FreshSave) {
            robocopy $realUser $testUser /MIR /NFL /NDL /NJH /NJS /NP | Out-Null
            if ($LASTEXITCODE -ge 8) { throw "robocopy of the saves failed with code $LASTEXITCODE" }
            $global:LASTEXITCODE = 0
        } else {
            # No saves to copy (or -FreshSave): start empty, not from the last run's leftovers.
            if (Test-Path $testUser) { Remove-Item $testUser -Recurse -Force }
            New-Item -ItemType Directory -Force $testUser | Out-Null
        }
    }
    if ($testUser -match '\s') { throw "path contains spaces: $testUser" }
    $gameArgs += "--app.user_root=$testUser"
}
if ($Fable2Saves) {
    if ($Fable2Saves -match '\s') { throw "path contains spaces: $Fable2Saves" }
    $gameArgs += "--fablepub.fable2_saves=$Fable2Saves"
}
$gameArgs += $Extra
if ($InputScript) { $env:FABLEPUB_INPUT_SCRIPT = $InputScript }
if ($Seed -ge 0) { $env:FABLEPUB_RANDOM_SEED = "$Seed" }
# A scripted run ignores the real mouse, so a hand on the mouse cannot disturb it.
if ($InputScript -and -not $Mouse) { $env:FABLEPUB_SCRIPT_ONLY = '1' }
try {
    $proc = Start-Process -FilePath $exe -ArgumentList $gameArgs -WorkingDirectory $root `
        -RedirectStandardOutput $out -RedirectStandardError $err -PassThru
} finally {
    Remove-Item Env:FABLEPUB_INPUT_SCRIPT -ErrorAction SilentlyContinue
    Remove-Item Env:FABLEPUB_SCRIPT_ONLY -ErrorAction SilentlyContinue
    Remove-Item Env:FABLEPUB_RANDOM_SEED -ErrorAction SilentlyContinue
}

$mouseJob = $null
if ($Mouse) {
    $mouseJob = Start-Job -ScriptBlock { param($tool, $id, $actions) & $tool -ProcessId $id -Script $actions } `
        -ArgumentList (Join-Path $root 'tools\post-mouse.ps1'), $proc.Id, $Mouse
}

$shotDir = Join-Path $work 'shots'
if ($Capture) {
    & (Join-Path $root 'tools\capture-window.ps1') -ProcessId $proc.Id -OutDir $shotDir -At $Capture `
        -Prefix "$Name-$stamp" -Crop $CaptureCrop | Out-Null
}
$elapsed = ((Get-Date) - $proc.StartTime).TotalSeconds
if (-not $proc.WaitForExit([int][Math]::Max(0, ($Seconds - $elapsed) * 1000))) {
    Stop-Process -Id $proc.Id -Force
    "stopped after ${Seconds}s"
} else {
    "exited with code $($proc.ExitCode)"
}
Start-Sleep -Milliseconds 500
if ($mouseJob) {
    Receive-Job $mouseJob -Wait -AutoRemoveJob | ForEach-Object { "mouse: $_" }
}
$main = if ((Test-Path $log) -and (Get-Item $log).Length -gt 0) { $log } else { $out }
"log: $main"
if ($Capture) {
    $files = $Capture | ForEach-Object {
        $n = if ($_ -eq [Math]::Floor($_)) { '{0}-{1}-{2:000}s.png' -f $Name, $stamp, $_ } else { '{0}-{1}-{2:000.00}s.png' -f $Name, $stamp, $_ }
        Join-Path $shotDir $n } |
        Where-Object { Test-Path $_ }
    if ($files) {
        & (Join-Path $root 'tools\contact-sheet.ps1') -Files $files -Columns 4 -Width 480 `
            -Out (Join-Path $shotDir "$Name-$stamp-sheet.png")
    }
}
