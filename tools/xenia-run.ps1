# Runs the game in Xenia Canary for a fixed time with scripted pad presses and screenshots, for
# Phase 5 validation against the recomp (see PLAN.md). Logs go to
# %LOCALAPPDATA%\fablepub-recomp\logs\<Name>-<time>.xenia.log, captures to ...\shots\<Name>-<time>.
#
# Usage: tools\xenia-run.ps1 [-Seconds 90] [-InputScript '40:A,44:A'] [-Capture 30,45]
#        [-Name xrun] [-Xenia <folder>] [-Package <path>] [-Extra @('--log_level=3')] [-KeepSave]
#
# Each run starts as a new player, like scripts\run-game.ps1 -FreshSave: the patron saves
# (content\<XUID>\5841091D) and the title's profile settings and achievements
# (content\<XUID>\FFFE07D1\00010000\<XUID>\5841091D.gpd) are deleted first (-KeepSave keeps them).
# The profile itself (signed in at boot through logged_profile_slot_0_xuid) stays.
#
# -InputScript takes the same "seconds:BUTTON" entries as scripts\run-game.ps1 (A B X Y LB RB LT RT
# UP DOWN LEFT RIGHT START BACK, plus LSUP LSDOWN LSLEFT LSRIGHT for the left stick), timed from
# Xenia's start. Xenia's keyboard driver reads the pad state with GetAsyncKeyState and only while
# its window has focus, and keystrokes from its window's key messages. So each press posts
# WM_SETFOCUS (Xenia then counts itself focused), posts the key messages to its window and sends the
# key as synthetic input. The keys are F13-F24 and other unused keys that xenia-canary.config.toml
# binds to the pad buttons (set up by tools\xenia-setup.ps1), so the window in front ignores them
# and Xenia does not need to be in front.
param(
    [int]$Seconds = 90,
    [string]$InputScript = '',
    [double[]]$Capture = @(),
    [string]$Name = 'xrun',
    [string]$Xenia = "$env:LOCALAPPDATA\fablepub-recomp\tools\xenia-canary",
    [string]$Package = '',
    [string[]]$Extra = @(),
    [switch]$KeepSave
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
if (-not $Package) { $Package = Join-Path $root 'rom\DC12B022C28B787CA06C53E00E9BE78589894ED558' }
$work = Join-Path $env:LOCALAPPDATA 'fablepub-recomp'
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$log = Join-Path $work "logs\$Name-$stamp.xenia.log"
$shots = Join-Path $work "shots\$Name-$stamp"
New-Item -ItemType Directory -Force (Split-Path $log), $shots | Out-Null

# Pad button -> virtual key bound in xenia-canary.config.toml.
$keys = @{
    A = 0x7C; B = 0x7D; X = 0x7E; Y = 0x7F; START = 0x80; BACK = 0x81
    UP = 0x82; DOWN = 0x83; LEFT = 0x84; RIGHT = 0x85; LT = 0x86; RT = 0x87; LB = 0xF6; RB = 0xF7
    LSUP = 0xF8; LSDOWN = 0xF9; LSLEFT = 0xFA; LSRIGHT = 0xFB
}

Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class XenKeys {
    [StructLayout(LayoutKind.Sequential)] public struct KEYBDINPUT { public ushort wVk, wScan; public uint dwFlags, time; public IntPtr dwExtraInfo; }
    [StructLayout(LayoutKind.Explicit)] public struct INPUT {
        [FieldOffset(0)] public uint type;
        [FieldOffset(8)] public KEYBDINPUT ki;
        [FieldOffset(8)] public long pad0; [FieldOffset(16)] public long pad1; [FieldOffset(24)] public long pad2; [FieldOffset(32)] public long pad3;  // 40 bytes on x64
    }
    [DllImport("user32.dll")] public static extern uint SendInput(uint n, INPUT[] inputs, int size);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint msg, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    public static uint Send(ushort vk, bool up) {
        var i = new INPUT[1];
        i[0].type = 1;  // INPUT_KEYBOARD
        i[0].ki.wVk = vk;
        i[0].ki.dwFlags = up ? 2u : 0u;  // KEYEVENTF_KEYUP
        return SendInput(1, i, Marshal.SizeOf(typeof(INPUT)));
    }
    public static string Press(IntPtr h, ushort vk, int holdMs) {
        const uint WM_SETFOCUS = 0x7, WM_KEYDOWN = 0x100, WM_KEYUP = 0x101;
        bool front = GetForegroundWindow() == h;  // in front, SendInput alone reaches its window
        PostMessage(h, WM_SETFOCUS, IntPtr.Zero, IntPtr.Zero);
        System.Threading.Thread.Sleep(20);
        if (!front) PostMessage(h, WM_KEYDOWN, (IntPtr)vk, (IntPtr)1);
        uint sent = Send(vk, false);
        System.Threading.Thread.Sleep(holdMs);
        Send(vk, true);
        if (!front) PostMessage(h, WM_KEYUP, (IntPtr)vk, unchecked((IntPtr)(int)0xC0000001));
        return (front ? "front" : "posted") + ", sendinput=" + sent;
    }
}
'@

$events = @()
foreach ($e in ($InputScript -split '[,;]' | Where-Object { $_.Trim() })) {
    $t, $b = $e.Trim() -split ':', 2
    $b = $b.ToUpperInvariant()
    if (-not $keys.ContainsKey($b)) { throw "Unknown button '$b' in '$e'" }
    $events += [pscustomobject]@{ T = [double]$t; Kind = 'press'; Vk = $keys[$b]; Label = $b }
}
foreach ($t in $Capture) { $events += [pscustomobject]@{ T = $t; Kind = 'shot'; Vk = 0; Label = '' } }
$events = $events | Sort-Object T

if (-not $KeepSave) {
    foreach ($profile in Get-ChildItem (Join-Path $Xenia 'content') -Directory -ErrorAction SilentlyContinue) {
        # The patron saves, and the title's profile settings and achievements (its GPD).
        $paths = @((Join-Path $profile.FullName '5841091D'),
                   (Join-Path $profile.FullName "FFFE07D1\00010000\$($profile.Name)\5841091D.gpd"))
        $paths | Where-Object { Test-Path $_ } | ForEach-Object { Remove-Item $_ -Recurse -Force }
    }
}

$argList = @("--log_file=`"$log`"") + $Extra + @("`"$Package`"")
$p = Start-Process -FilePath (Join-Path $Xenia 'xenia_canary.exe') -ArgumentList $argList -WorkingDirectory $Xenia -PassThru
$start = Get-Date
"xenia pid $($p.Id)"

foreach ($ev in $events) {
    $wait = $ev.T - ((Get-Date) - $start).TotalSeconds
    if ($wait -gt 0) { Start-Sleep -Milliseconds ([int]($wait * 1000)) }
    if ($p.HasExited) { "xenia exited at $([int]((Get-Date) - $start).TotalSeconds)s"; break }
    $p.Refresh()
    $h = $p.MainWindowHandle
    if ($h -eq [IntPtr]::Zero) { "$($ev.T)s: no window yet"; continue }
    if ($ev.Kind -eq 'press') {
        "$($ev.T)s: $($ev.Label) (" + [XenKeys]::Press($h, [uint16]$ev.Vk, 120) + ')'
    } else {
        & (Join-Path $root 'tools\capture-window.ps1') -ProcessId $p.Id -OutDir $shots -At 0 -Prefix ('{0}-{1:000.0}s' -f $Name, $ev.T) | Out-Null
    }
}
$left = $Seconds - ((Get-Date) - $start).TotalSeconds
if ($left -gt 0) { Start-Sleep -Milliseconds ([int]($left * 1000)) }
if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force }
Start-Sleep -Milliseconds 500
$files = @(Get-ChildItem $shots -Filter *.png -ErrorAction SilentlyContinue | Sort-Object Name | ForEach-Object FullName)
if ($files.Count -gt 0) {
    & (Join-Path $root 'tools\contact-sheet.ps1') -Files $files -Columns 4 -Width 480 -Out "$shots-sheet.png" | Out-Null
    "sheet: $shots-sheet.png"
}
"log: $log"
