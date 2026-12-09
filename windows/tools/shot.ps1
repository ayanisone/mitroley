# Opens momolay on a session, waits, and saves a picture of its window (for checking the look by eye).
#   powershell -File tools\shot.ps1 <session> <out.png> [seconds] [keep]
# Leaves the app running only when "keep" is given.
param([string]$session, [string]$out, [double]$wait = 4, [string]$keep = "", [int]$width = 1600, [int]$height = 1000, [int]$crop = 420)
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class Win {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint flags);
    [DllImport("user32.dll")] public static extern bool MoveWindow(IntPtr h, int x, int y, int w, int hh, bool repaint);
}
"@
[Win]::SetProcessDPIAware() | Out-Null
$root = Split-Path -Parent $PSScriptRoot
$exe = Join-Path $root "b\Release\momolay.exe"
$p = Start-Process $exe -ArgumentList "`"$session`"" -PassThru
$deadline = (Get-Date).AddSeconds(20)
while ($p.MainWindowHandle -eq 0 -and (Get-Date) -lt $deadline) { Start-Sleep -Milliseconds 200; $p.Refresh() }
$h = $p.MainWindowHandle
[Win]::MoveWindow($h, 0, 0, $width, $height, $true) | Out-Null
[Win]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds ([int]($wait * 1000))
$r = New-Object Win+RECT
[Win]::GetWindowRect($h, [ref]$r) | Out-Null
$w = $r.Right - $r.Left; $hh = $r.Bottom - $r.Top
$bmp = New-Object System.Drawing.Bitmap $w, $hh
$g = [System.Drawing.Graphics]::FromImage($bmp)
# The window's own picture (PW_RENDERFULLCONTENT), so whatever else is on the screen does not get in the way.
$dc = $g.GetHdc()
$ok = [Win]::PrintWindow($h, $dc, 2)
$g.ReleaseHdc($dc)
if (-not $ok) { $g.CopyFromScreen($r.Left, $r.Top, 0, 0, $bmp.Size) }
New-Item -ItemType Directory -Force (Split-Path -Parent $out) | Out-Null
$bmp.Save($out, [System.Drawing.Imaging.ImageFormat]::Png)
if ($crop -gt 0) {
    # The bottom of the window, where the dock is, on its own.
    $c = $bmp.Clone((New-Object System.Drawing.Rectangle 0, ($hh - $crop), $w, $crop), $bmp.PixelFormat)
    $c.Save(($out -replace "\.png$", "-dock.png"), [System.Drawing.Imaging.ImageFormat]::Png)
}
"$out ${w}x${hh} pid $($p.Id)"
if ($keep -eq "") { Stop-Process -Id $p.Id -Force }


