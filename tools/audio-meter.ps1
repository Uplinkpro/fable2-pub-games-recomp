# Samples the Windows audio-session peak level of one process (like the volume mixer's meter),
# without recording anything. Prints a timeline and a summary.
# Usage: tools\audio-meter.ps1 -ProcessId 1234 [-Seconds 60] [-IntervalMs 250]
param(
    [Parameter(Mandatory)] [int]$ProcessId,
    [int]$Seconds = 60,
    [int]$IntervalMs = 250
)

Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;

namespace AudioMeter {
  [ComImport, Guid("BCDE0395-E52F-467C-8E3D-C4579291692E")] class MMDeviceEnumeratorCom {}

  [Guid("A95664D2-9614-4F35-A746-DE8DB63617E6"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
  interface IMMDeviceEnumerator {
    int NotImpl1();
    [PreserveSig] int GetDefaultAudioEndpoint(int dataFlow, int role, out IMMDevice device);
  }
  [Guid("D666063F-1587-4E43-81F1-B948E807363F"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
  interface IMMDevice {
    [PreserveSig] int Activate(ref Guid iid, int clsCtx, IntPtr activationParams,
                               [MarshalAs(UnmanagedType.IUnknown)] out object iface);
  }
  [Guid("77AA99A0-1BD6-484F-8BC7-2C654C9A9B6F"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
  interface IAudioSessionManager2 {
    int NotImpl1(); int NotImpl2();
    [PreserveSig] int GetSessionEnumerator(out IAudioSessionEnumerator e);
  }
  [Guid("E2F5BB11-0570-40CA-ACDD-3AA01277DEE8"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
  interface IAudioSessionEnumerator {
    [PreserveSig] int GetCount(out int count);
    [PreserveSig] int GetSession(int index, out IAudioSessionControl2 session);
  }
  [Guid("bfb7ff88-7239-4fc9-8fa2-07c950be9c6d"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
  interface IAudioSessionControl2 {
    // IAudioSessionControl: 9 methods; IAudioSessionControl2: GetSessionIdentifier,
    // GetSessionInstanceIdentifier, then GetProcessId.
    int NotImpl0(); int NotImpl1(); int NotImpl2(); int NotImpl3(); int NotImpl4();
    int NotImpl5(); int NotImpl6(); int NotImpl7(); int NotImpl8();
    int NotImpl9(); int NotImpl10();
    [PreserveSig] int GetProcessId(out uint pid);
  }
  [Guid("C02216F6-8C67-4B5B-9D00-D008E73E0064"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
  interface IAudioMeterInformation {
    [PreserveSig] int GetPeakValue(out float peak);
  }

  public static class Meter {
    // Peak of the sessions owned by pid on the default render device, or -1 when it has none.
    public static float Peak(uint pid) {
      var enumerator = (IMMDeviceEnumerator)new MMDeviceEnumeratorCom();
      IMMDevice device;
      if (enumerator.GetDefaultAudioEndpoint(0 /*eRender*/, 1 /*eMultimedia*/, out device) != 0) return -2;
      Guid iid = typeof(IAudioSessionManager2).GUID;
      object o;
      if (device.Activate(ref iid, 1 /*CLSCTX_INPROC_SERVER*/, IntPtr.Zero, out o) != 0) return -2;
      var manager = (IAudioSessionManager2)o;
      IAudioSessionEnumerator sessions;
      manager.GetSessionEnumerator(out sessions);
      int count;
      sessions.GetCount(out count);
      float best = -1;
      for (int i = 0; i < count; i++) {
        IAudioSessionControl2 s;
        sessions.GetSession(i, out s);
        uint spid;
        s.GetProcessId(out spid);
        if (spid != pid) continue;
        float p;
        ((IAudioMeterInformation)s).GetPeakValue(out p);
        best = Math.Max(best, p);
      }
      return best;
    }
  }
}
'@

$samples = New-Object System.Collections.Generic.List[object]
$start = Get-Date
while (((Get-Date) - $start).TotalSeconds -lt $Seconds) {
    if (-not (Get-Process -Id $ProcessId -ErrorAction SilentlyContinue)) { break }
    $peak = [AudioMeter.Meter]::Peak([uint32]$ProcessId)
    $samples.Add([pscustomobject]@{ t = [Math]::Round(((Get-Date) - $start).TotalSeconds, 1); peak = $peak })
    Start-Sleep -Milliseconds $IntervalMs
}
$audible = @($samples | Where-Object { $_.peak -gt 0.001 })
"samples: $($samples.Count), with a session: $(@($samples | Where-Object { $_.peak -ge 0 }).Count), audible (peak > 0.001): $($audible.Count)"
if ($samples.Count) { "max peak: {0:N3}" -f (($samples | Measure-Object peak -Maximum).Maximum) }
# One line per second: the loudest sample in that second, as a bar.
$samples | Group-Object { [int][Math]::Floor($_.t) } | ForEach-Object {
    $m = ($_.Group | Measure-Object peak -Maximum).Maximum
    $bar = if ($m -gt 0) { '#' * [int][Math]::Ceiling($m * 40) } elseif ($m -lt 0) { '(no session)' } else { '' }
    '{0,4}s {1,6:N3} {2}' -f $_.Name, $m, $bar
}
