# Sets up a portable Xenia Canary for Phase 5 validation runs (tools\xenia-run.ps1).
#
# Usage: tools\xenia-setup.ps1 [-Xenia <folder>] [-Xuid <profile XUID>] [-Seed N]
#
# 1. Unpack Xenia Canary (xenia_canary_windows_.zip from github.com/xenia-canary/xenia-canary-releases,
#    build 02d2cb5 was used) into the folder, default %LOCALAPPDATA%\fablepub-recomp\tools\xenia-canary.
# 2. Start it once with the game so it writes xenia-canary.config.toml, create a profile when the
#    game asks for a sign-in (Xenia's own Sign In window: Create Profile), and note its XUID.
# 3. Run this script with -Xuid. It makes the folder portable, gives the title its full license,
#    makes the keyboard pad 0 with the pad buttons on F13-F24 and other unused keys (the keys
#    xenia-run.ps1 sends), signs the profile in at boot, and writes the fscommand-logging patch.
#    -Seed N (0-32767) adds the fixed-random-seed patch, the same as scripts\run-game.ps1 -Seed N.
param(
    [string]$Xenia = "$env:LOCALAPPDATA\fablepub-recomp\tools\xenia-canary",
    [string]$Xuid = '',
    [int]$Seed = -1
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$cfg = Join-Path $Xenia 'xenia-canary.config.toml'
if (-not (Test-Path (Join-Path $Xenia 'xenia_canary.exe'))) { throw "No xenia_canary.exe in $Xenia" }
if (-not (Test-Path (Join-Path $Xenia 'portable.txt'))) { New-Item -ItemType File (Join-Path $Xenia 'portable.txt') | Out-Null }
if (-not (Test-Path $cfg)) { throw "No $cfg yet: start Xenia once with the game, then run this again." }

$values = [ordered]@{
    license_mask = '1'; hid = '"winkey"'; keyboard_mode = '1'
    keybind_a = '"0x7C"'; keybind_b = '"0x7D"'; keybind_x = '"0x7E"'; keybind_y = '"0x7F"'
    keybind_start = '"0x80"'; keybind_back = '"0x81"'
    keybind_dpad_up = '"0x82"'; keybind_dpad_down = '"0x83"'; keybind_dpad_left = '"0x84"'; keybind_dpad_right = '"0x85"'
    keybind_left_trigger = '"0x86"'; keybind_right_trigger = '"0x87"'
    keybind_left_shoulder = '"0xF6"'; keybind_right_shoulder = '"0xF7"'
    keybind_left_thumb_up = '"0xF8"'; keybind_left_thumb_down = '"0xF9"'
    keybind_left_thumb_left = '"0xFA"'; keybind_left_thumb_right = '"0xFB"'
    # Unbound, so the real keyboard cannot reach the game while a run fakes the window's focus.
    keybind_guide = '""'; keybind_left_thumb = '""'; keybind_right_thumb = '""'
    keybind_right_thumb_up = '""'; keybind_right_thumb_down = '""'
    keybind_right_thumb_left = '""'; keybind_right_thumb_right = '""'
}
if ($Xuid) { $values['logged_profile_slot_0_xuid'] = '"' + $Xuid + '"' }

$text = Get-Content $cfg -Raw
foreach ($k in $values.Keys) {
    $pattern = "(?m)^($([regex]::Escape($k))\s*=\s*)(""[^""]*""|\S+)"
    if ($text -notmatch $pattern) { throw "$k not found in $cfg" }
    $text = [regex]::Replace($text, $pattern, { param($m) $m.Groups[1].Value + $values[$k] })
}
Set-Content $cfg $text -NoNewline -Encoding utf8

if ($Seed -ge 0) { python (Join-Path $root 'tools\xenia-fscmd-patch.py') $Xenia --seed $Seed }
else { python (Join-Path $root 'tools\xenia-fscmd-patch.py') $Xenia }
"Xenia set up in $Xenia" + $(if ($Xuid) { " (profile $Xuid signs in at boot)" } else { ' (pass -Xuid to sign a profile in at boot)' })
