# Does copying a window with BitBlt (what the helper does) see what Edge draws, or black?
# Opens a red page in Edge, then copies its window both ways and counts pixels.
$o='\\tsclient\lab\out.txt'
try {
Add-Type -ReferencedAssemblies System.Drawing @"
using System; using System.Runtime.InteropServices;
public static class EC {
 [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr h, out RECT r);
 [DllImport("user32.dll")] static extern IntPtr GetWindowDC(IntPtr h);
 [DllImport("user32.dll")] static extern int ReleaseDC(IntPtr h, IntPtr dc);
 [DllImport("user32.dll")] static extern bool PrintWindow(IntPtr h, IntPtr dc, uint f);
 [DllImport("gdi32.dll")] static extern IntPtr CreateCompatibleDC(IntPtr dc);
 [DllImport("gdi32.dll")] static extern IntPtr CreateDIBSection(IntPtr dc, ref BMI b, uint u, out IntPtr bits, IntPtr s, uint o);
 [DllImport("gdi32.dll")] static extern IntPtr SelectObject(IntPtr dc, IntPtr o);
 [DllImport("gdi32.dll")] static extern bool BitBlt(IntPtr d, int x, int y, int w, int h, IntPtr s, int sx, int sy, uint rop);
 [DllImport("gdi32.dll")] static extern bool GdiFlush();
 public struct RECT { public int l, t, r, b; }
 delegate bool EnumProc(IntPtr h, IntPtr l);
 [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc f, IntPtr l);
 [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
 [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetClassName(IntPtr h, System.Text.StringBuilder s, int n);
 public static IntPtr Find() { IntPtr best = IntPtr.Zero; int area = 0;
  EnumWindows((h, l) => { var c = new System.Text.StringBuilder(64); GetClassName(h, c, 64); RECT r;
   if (IsWindowVisible(h) && c.ToString() == "Chrome_WidgetWin_1" && GetWindowRect(h, out r) && (r.r - r.l) * (r.b - r.t) > area) { area = (r.r - r.l) * (r.b - r.t); best = h; } return true; }, IntPtr.Zero);
  return best; }
 [StructLayout(LayoutKind.Sequential)] public struct BMI { public int size, w, h; public short planes, bits; public int comp, img, xp, yp, used, imp; }
 public static string Look(IntPtr h, bool print) {
  RECT r; GetWindowRect(h, out r); int w = r.r - r.l, hh = r.b - r.t;
  var mem = CreateCompatibleDC(IntPtr.Zero); var bmi = new BMI { size = 40, w = w, h = -hh, planes = 1, bits = 32 }; IntPtr bits;
  SelectObject(mem, CreateDIBSection(mem, ref bmi, 0, out bits, IntPtr.Zero, 0));
  var dc = GetWindowDC(h); if (print) PrintWindow(h, mem, 2); else BitBlt(mem, 0, 0, w, hh, dc, 0, 0, 0x00CC0020); GdiFlush(); ReleaseDC(h, dc);
  var px = new int[w * hh]; Marshal.Copy(bits, px, 0, px.Length);
  int black = 0, red = 0; foreach (var p in px) { int c = p & 0xffffff; if (c == 0) black++; if (((c >> 16) & 255) > 200 && ((c >> 8) & 255) < 90 && (c & 255) < 90) red++; }
  return (print ? "PrintWindow" : "BitBlt") + " " + w + "x" + hh + ": black " + (100 * black / px.Length) + "%, red " + (100 * red / px.Length) + "%";
 } }
"@
$p = Start-Process 'C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe' -PassThru -ArgumentList '--no-first-run','--new-window','data:text/html,<body style="background:%23e02020"></body>'
$h = [IntPtr]::Zero; for ($i = 0; $i -lt 60 -and $h -eq [IntPtr]::Zero; $i++) { Start-Sleep 1; $h = [EC]::Find() }
if ($h -eq [IntPtr]::Zero) { "no Edge window" | Out-File -Encoding utf8 $o } else {
  Start-Sleep 5
  [EC]::Look($h, $false) | Out-File -Encoding utf8 $o
  [EC]::Look($h, $true) | Out-File -Append -Encoding utf8 $o
  Get-Process msedge -EA 0 | Stop-Process -Force -EA 0 }
} catch { "error: $_" | Out-File -Append -Encoding utf8 $o }
'done' | Out-File -Append -Encoding utf8 $o
