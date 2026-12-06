# Plays the recompiled game. Copies the build and the game files to a local drive first (only what
# changed), because starting it straight from the network share is slow and stutters while code
# pages in. Saves live in %APPDATA%\fablepub\user either way.
#
# Usage: scripts\play.ps1 [-Config Release] [-Keyboard]
#   -Keyboard  also lets the keyboard act as a controller (hid.mnk_mode). Default keys: A = Space,
#              B = Backspace, X = L, Y = P, START = Enter, BACK = Tab, left stick = WASD,
#              D-pad = Shift+arrow keys. The window must have focus.
param(
    [string]$Config = 'Release',
    [switch]$Keyboard
)

$root = Split-Path -Parent $PSScriptRoot
$work = Join-Path $env:LOCALAPPDATA 'fablepub-recomp'
$buildDir = Join-Path $root "out\build\win-amd64\$Config"
if (-not (Test-Path (Join-Path $buildDir 'fablepub.exe'))) {
    throw "No $Config build yet. Build it with: scripts\build-game.cmd $Config"
}

$binDir = Join-Path $work "bin\$Config"
robocopy $buildDir $binDir /MIR /XD user logs /NFL /NDL /NJH /NJS /NP | Out-Null
if ($LASTEXITCODE -ge 8) { throw "copying the build failed (robocopy code $LASTEXITCODE)" }

$assets = Join-Path $work 'assets'
if (-not (Test-Path (Join-Path $assets 'default.xex'))) {
    robocopy (Join-Path $root 'assets') $assets /MIR /NFL /NDL /NJH /NJS /NP | Out-Null
    if ($LASTEXITCODE -ge 8) { throw "copying the game files failed (robocopy code $LASTEXITCODE)" }
}
$global:LASTEXITCODE = 0

# Start-Process does not quote arguments; these local paths have no spaces.
$gameArgs = @("--game_data_root=$assets")
if ($Keyboard) { $gameArgs += '--hid.mnk_mode=true' }
Start-Process -FilePath (Join-Path $binDir 'fablepub.exe') -ArgumentList $gameArgs -WorkingDirectory $binDir
"Started fablepub ($Config) from $binDir"
