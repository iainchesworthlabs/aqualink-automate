# Reads (and for the temperatures, sets) the simulated hardware of the training emulator.
# Run with the 32-bit PowerShell: C:\Windows\SysWOW64\WindowsPowerShell\v1.0\powershell.exe
param([string]$Log = "relays.log", [int]$Seconds = 1500, [int]$Water = -1)
$env:PATH = "C:\Program Files (x86)\Alwin32;" + $env:PATH
Add-Type @"
using System.Runtime.InteropServices;
public static class Io {
  [DllImport("iodll.dll", CallingConvention=CallingConvention.Cdecl)] public static extern byte GetRelay(int i);
  [DllImport("iodll.dll", CallingConvention=CallingConvention.Cdecl)] public static extern byte GetOptions();
  [DllImport("iodll.dll", CallingConvention=CallingConvention.Cdecl)] public static extern byte GetOptions_S2();
  [DllImport("iodll.dll", CallingConvention=CallingConvention.Cdecl)] public static extern void SetWaterDegF(int v);
}
"@
if ($Water -ge 0) { [Io]::SetWaterDegF($Water) }
$end = (Get-Date).AddSeconds($Seconds); $last = ""
while ((Get-Date) -lt $end) {
  $r = (0..15 | ForEach-Object { [Io]::GetRelay($_) }) -join " "
  $s = "S1=$([Io]::GetOptions()) S2=$([Io]::GetOptions_S2()) relays=$r"
  if ($s -ne $last) { "$((Get-Date).ToString('HH:mm:ss.fff')) $s" | Tee-Object -FilePath $Log -Append; $last = $s }
  Start-Sleep -Milliseconds 500
}
