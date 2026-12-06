# Captures a process's main window to PNG files at given offsets (seconds after start),
# using PrintWindow(PW_RENDERFULLCONTENT) so D3D12 flip-model windows capture even when covered.
# Usage: tools\capture-window.ps1 -ProcessId 1234 -OutDir C:\path -At 5,15,30
param(
    [Parameter(Mandatory)] [int]$ProcessId,
    [Parameter(Mandatory)] [string]$OutDir,
    [int[]]$At = @(10, 20, 40),
    [string]$Prefix = 'frame'
)

Add-Type -AssemblyName System.Drawing
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class WinCap {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
    [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr ctx);
}
'@
# Without this, a DPI-unaware PowerShell gets scaled (logical) window sizes, the bitmap is too
# small, and only the top-left part of the frame is captured.
# -4 = DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2.
[void][WinCap]::SetThreadDpiAwarenessContext([IntPtr]::new(-4))

New-Item -ItemType Directory -Force $OutDir | Out-Null
$start = Get-Date
foreach ($t in ($At | Sort-Object)) {
    $wait = $t - ((Get-Date) - $start).TotalSeconds
    if ($wait -gt 0) { Start-Sleep -Milliseconds ([int]($wait * 1000)) }
    $p = Get-Process -Id $ProcessId -ErrorAction SilentlyContinue
    if (-not $p) { "process exited before ${t}s"; break }
    $p.Refresh()
    $h = $p.MainWindowHandle
    if ($h -eq [IntPtr]::Zero) { "${t}s: no main window yet"; continue }
    $r = New-Object WinCap+RECT
    [void][WinCap]::GetClientRect($h, [ref]$r)
    $w = [Math]::Max(1, $r.Right - $r.Left); $hgt = [Math]::Max(1, $r.Bottom - $r.Top)
    $bmp = New-Object System.Drawing.Bitmap $w, $hgt
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $hdc = $g.GetHdc()
    # 1 = PW_CLIENTONLY, 2 = PW_RENDERFULLCONTENT
    $ok = [WinCap]::PrintWindow($h, $hdc, 3)
    $g.ReleaseHdc($hdc); $g.Dispose()
    $file = Join-Path $OutDir ('{0}-{1:000}s.png' -f $Prefix, $t)
    $bmp.Save($file, [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
    "${t}s: $($w)x$($hgt) title='$($p.MainWindowTitle)' printwindow=$ok -> $file"
}
