# Posts mouse messages to a process's main window at given offsets (seconds after the process
# started). This tests the game's pointer input through the real window path (SDL mouse events)
# without moving the cursor or needing the window in front. Positions are fractions of the client
# area (0.5x0.5 is the centre).
#
# Usage: tools\post-mouse.ps1 -ProcessId 1234 -Script '10:click@0.5x0.5,12:wheel@-1,14:rclick'
# Actions: click@FxF  hold@FxF (long press)  rclick@FxF  mclick@FxF  x1click@FxF  x2click@FxF
#          wheel@N  move@FxF  drag@FxF>FxF (position optional, default the centre)
param(
    [Parameter(Mandatory)] [int]$ProcessId,
    [Parameter(Mandatory)] [string]$Script
)

Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class WinMouse {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint msg, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr ctx);
}
'@
# Physical pixels, like the game's DPI-aware window (-4 = PER_MONITOR_AWARE_V2).
[void][WinMouse]::SetThreadDpiAwarenessContext([IntPtr]::new(-4))

$WM_MOUSEMOVE = 0x200; $WM_MOUSEWHEEL = 0x20A
$buttons = @{  # down message, up message, MK_ flag, XBUTTON number
    click   = @(0x201, 0x202, 0x01, 0)
    rclick  = @(0x204, 0x205, 0x02, 0)
    mclick  = @(0x207, 0x208, 0x10, 0)
    x1click = @(0x20B, 0x20C, 0x20, 1)
    x2click = @(0x20B, 0x20C, 0x40, 2)
}

function Pack([int]$low, [int]$high) { [IntPtr]([int64](($high -shl 16) -bor ($low -band 0xFFFF))) }

$proc = Get-Process -Id $ProcessId -ErrorAction Stop
$start = $proc.StartTime

$entries = foreach ($item in ($Script -split '[,;]')) {
    $colon = $item.IndexOf(':')
    if ($colon -lt 0) { continue }
    [pscustomobject]@{ At = [double]$item.Substring(0, $colon); Action = $item.Substring($colon + 1) }
}

foreach ($e in ($entries | Sort-Object At)) {
    $wait = $e.At - ((Get-Date) - $start).TotalSeconds
    if ($wait -gt 0) { Start-Sleep -Milliseconds ([int]($wait * 1000)) }
    $proc = Get-Process -Id $ProcessId -ErrorAction SilentlyContinue
    if (-not $proc) { "process exited before $($e.At)s"; break }
    $h = $proc.MainWindowHandle
    if ($h -eq [IntPtr]::Zero) { "$($e.At)s: no main window"; continue }
    $r = New-Object WinMouse+RECT
    [void][WinMouse]::GetClientRect($h, [ref]$r)
    $width = $r.Right - $r.Left; $height = $r.Bottom - $r.Top
    $verb, $arg = $e.Action -split '@', 2
    function At([string]$fraction) {
        if (-not $fraction) { $fraction = '0.5x0.5' }
        $fx, $fy = $fraction -split 'x'
        @([int]([double]$fx * $width), [int]([double]$fy * $height))
    }
    if ($buttons.ContainsKey($verb)) {
        $down, $up, $flag, $xbutton = $buttons[$verb]
        $x, $y = At $arg
        [void][WinMouse]::PostMessage($h, $WM_MOUSEMOVE, [IntPtr]::Zero, (Pack $x $y))
        Start-Sleep -Milliseconds 30
        [void][WinMouse]::PostMessage($h, $down, (Pack $flag $xbutton), (Pack $x $y))
        Start-Sleep -Milliseconds 70
        [void][WinMouse]::PostMessage($h, $up, (Pack 0 $xbutton), (Pack $x $y))
    } elseif ($verb -eq 'hold') {  # a long press
        $x, $y = At $arg
        [void][WinMouse]::PostMessage($h, $WM_MOUSEMOVE, [IntPtr]::Zero, (Pack $x $y))
        Start-Sleep -Milliseconds 30
        [void][WinMouse]::PostMessage($h, 0x201, [IntPtr]1, (Pack $x $y))
        Start-Sleep -Milliseconds 700
        [void][WinMouse]::PostMessage($h, 0x202, [IntPtr]::Zero, (Pack $x $y))
    } elseif ($verb -eq 'move') {
        $x, $y = At $arg
        [void][WinMouse]::PostMessage($h, $WM_MOUSEMOVE, [IntPtr]::Zero, (Pack $x $y))
    } elseif ($verb -eq 'wheel') {
        $x, $y = At ''
        $p = New-Object WinMouse+POINT
        $p.X = $x; $p.Y = $y
        [void][WinMouse]::ClientToScreen($h, [ref]$p)  # WM_MOUSEWHEEL takes screen coordinates
        [void][WinMouse]::PostMessage($h, $WM_MOUSEWHEEL, (Pack 0 ([int]([double]$arg * 120))), (Pack $p.X $p.Y))
    } elseif ($verb -eq 'drag') {
        $from, $to = $arg -split '>'
        $x0, $y0 = At $from
        $x1, $y1 = At $to
        [void][WinMouse]::PostMessage($h, $WM_MOUSEMOVE, [IntPtr]::Zero, (Pack $x0 $y0))
        Start-Sleep -Milliseconds 30
        [void][WinMouse]::PostMessage($h, 0x201, [IntPtr]1, (Pack $x0 $y0))
        for ($i = 1; $i -le 8; $i++) {
            Start-Sleep -Milliseconds 40
            $x = [int]($x0 + ($x1 - $x0) * $i / 8); $y = [int]($y0 + ($y1 - $y0) * $i / 8)
            [void][WinMouse]::PostMessage($h, $WM_MOUSEMOVE, [IntPtr]1, (Pack $x $y))
        }
        Start-Sleep -Milliseconds 40
        [void][WinMouse]::PostMessage($h, 0x202, [IntPtr]::Zero, (Pack $x1 $y1))
    } else {
        "$($e.At)s: unknown action '$($e.Action)'"
        continue
    }
    $front = [WinMouse]::GetForegroundWindow() -eq $h
    "$($e.At)s: $($e.Action) on ${width}x$height (window in front: $front)"
}
