# Runs the recompiled game for a fixed time and keeps its logs on a local drive
# (logging to the network share costs ~150 ms per line).
# Usage: scripts\run-game.ps1 [-Config Debug] [-Seconds 60] [-LogLevel info] [-Name run]
#        [-InputScript '24:A,36:A'] [-Extra @('--foo=bar')]
# -InputScript sets FABLEPUB_INPUT_SCRIPT: "seconds:BUTTON" pad presses delivered through the
# game's own keystroke polling (needs the FABLEPUB_DIAG_HOOKS build option, on by default).
# Buttons: A B X Y LB RB LT RT UP DOWN LEFT RIGHT START BACK.
param(
    [string]$Config = 'Debug',
    [int]$Seconds = 60,
    [string]$LogLevel = 'info',
    [string]$Name = 'run',
    [string]$InputScript = '',
    [string[]]$Extra = @()
)

$root = Split-Path -Parent $PSScriptRoot
$exe = Join-Path $root "out\build\win-amd64\$Config\fablepub.exe"
$logDir = Join-Path $env:LOCALAPPDATA 'fablepub-recomp\logs'
New-Item -ItemType Directory -Force $logDir | Out-Null
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$log = Join-Path $logDir "$Name-$stamp.log"
$out = Join-Path $logDir "$Name-$stamp.stdout.log"
$err = Join-Path $logDir "$Name-$stamp.stderr.log"

# Start-Process does not quote arguments, so keep paths free of spaces: the game root is
# relative to the working directory, and the log lives under %LOCALAPPDATA%.
$gameArgs = @('--game_data_root=assets', "--log.level=$LogLevel", "--log.file_name=$log") + $Extra
if ($log -match '\s') { throw "log path contains spaces: $log" }
if ($InputScript) { $env:FABLEPUB_INPUT_SCRIPT = $InputScript }
try {
    $p = Start-Process -FilePath $exe -ArgumentList $gameArgs -WorkingDirectory $root `
        -RedirectStandardOutput $out -RedirectStandardError $err -PassThru
} finally {
    Remove-Item Env:FABLEPUB_INPUT_SCRIPT -ErrorAction SilentlyContinue
}
if (-not $p.WaitForExit($Seconds * 1000)) {
    Stop-Process -Id $p.Id -Force
    "stopped after ${Seconds}s"
} else {
    "exited with code $($p.ExitCode)"
}
Start-Sleep -Milliseconds 500
$main = if ((Test-Path $log) -and (Get-Item $log).Length -gt 0) { $log } else { $out }
"log: $main"
