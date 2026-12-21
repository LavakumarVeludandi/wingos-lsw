# Can a program in the session read a window's pixels faster than Remote Desktop sends them?
# Starts spin.ps1 (redraws without end), then for 3 s each copies its window with BitBlt and with
# PrintWindow as fast as it can, counting copies and how many differ from the one before.
$o='\\tsclient\lab\out.txt'
try {
Add-Type -ReferencedAssemblies System.Drawing @"
using System; using System.Runtime.InteropServices; using System.Diagnostics;
public static class Cap {
 [DllImport("user32.dll")] static extern IntPtr FindWindow(string c, string t);
 [DllImport("user32.dll")] static extern bool GetClientRect(IntPtr h, out RECT r);
 [DllImport("user32.dll")] static extern IntPtr GetDC(IntPtr h);
 [DllImport("user32.dll")] static extern int ReleaseDC(IntPtr h, IntPtr dc);
 [DllImport("user32.dll")] static extern bool PrintWindow(IntPtr h, IntPtr dc, uint f);
 [DllImport("gdi32.dll")] static extern IntPtr CreateCompatibleDC(IntPtr dc);
 [DllImport("gdi32.dll")] static extern IntPtr CreateDIBSection(IntPtr dc, ref BMI b, uint u, out IntPtr bits, IntPtr s, uint o);
 [DllImport("gdi32.dll")] static extern IntPtr SelectObject(IntPtr dc, IntPtr o);
 [DllImport("gdi32.dll")] static extern bool BitBlt(IntPtr d, int x, int y, int w, int h, IntPtr s, int sx, int sy, uint rop);
 [DllImport("gdi32.dll")] static extern bool GdiFlush();
 public struct RECT { public int l, t, r, b; }
 [StructLayout(LayoutKind.Sequential)] public struct BMI { public int size, w, h; public short planes, bits; public int comp, img, xp, yp, used, imp; }
 public static string Run(string title, bool print) {
  IntPtr h = IntPtr.Zero; for (int i = 0; i < 100 && h == IntPtr.Zero; i++) { h = FindWindow(null, title); System.Threading.Thread.Sleep(100); }
  if (h == IntPtr.Zero) return "no window";
  RECT r; GetClientRect(h, out r); int w = r.r, hh = r.b;
  var src = GetDC(h); var mem = CreateCompatibleDC(src);
  var bmi = new BMI { size = 40, w = w, h = -hh, planes = 1, bits = 32 }; IntPtr bits; var dib = CreateDIBSection(mem, ref bmi, 0, out bits, IntPtr.Zero, 0); SelectObject(mem, dib);
  var band = new int[w * 40];
  int n = 0, changed = 0; long last = 0; var sw = Stopwatch.StartNew(); double worst = 0;
  while (sw.ElapsedMilliseconds < 3000) {
   var t = sw.Elapsed.TotalMilliseconds;
   if (print) PrintWindow(h, mem, 3); else BitBlt(mem, 0, 0, w, hh, src, 0, 0, 0x00CC0020);
   GdiFlush(); worst = Math.Max(worst, sw.Elapsed.TotalMilliseconds - t); n++;
   long sum = 0; int y0 = Math.Min(200, hh - 40); Marshal.Copy(new IntPtr(bits.ToInt64() + (long)y0 * w * 4), band, 0, band.Length);
   for (int i = 0; i < band.Length; i += 3) sum = sum * 31 + band[i];
   if (sum != last) { changed++; last = sum; }
  }
  ReleaseDC(h, src);
  return (print ? "PrintWindow" : "BitBlt") + ": " + w + "x" + hh + ", " + (n / 3) + " copies a second, " + (changed / 3) + " different a second, slowest copy " + Math.Round(worst, 1) + " ms";
 } }
"@
} catch { "compile: $_" | Out-File -Encoding utf8 $o }
$env:LAB_QUIET='1'; Start-Process powershell.exe -ArgumentList '-NoProfile -STA -WindowStyle Hidden -ExecutionPolicy Bypass -File \\tsclient\lab\spin.ps1'
Start-Sleep 2
try { [Cap]::Run('lsw-lab', $false) | Out-File -Encoding utf8 $o; [Cap]::Run('lsw-lab', $true) | Out-File -Append -Encoding utf8 $o } catch { "error: $_" | Out-File -Append -Encoding utf8 $o }
Start-Sleep 4; 'done' | Out-File -Append -Encoding utf8 $o
