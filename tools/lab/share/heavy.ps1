# A big window titled lsw-lab whose whole inside changes on every paint (text
# scrolling by, as when scrolling a page), for 12 seconds: the heavy case.
Add-Type -ReferencedAssemblies System.Windows.Forms,System.Drawing @"
using System; using System.Drawing; using System.Windows.Forms;
public class H : Form { public int n = 0; Font f = new Font("Segoe UI", 11);
 public H() { Text="lsw-lab"; BackColor=Color.White; DoubleBuffered=true; StartPosition=FormStartPosition.Manual; Bounds=new Rectangle(60,60,1400,900); }
 protected override void OnPaint(PaintEventArgs e) { n++; int off = n * 6 % 22;
  for (int i = -1; i < 42; i++) e.Graphics.DrawString("Line " + (i + n * 6 / 22) + "  The quick brown fox jumps over the lazy dog, again and again, 0123456789 abcdefghijklmnopqrstuvwxyz", f, Brushes.Black, 10, i * 22 - off);
  if (Environment.TickCount - start < 12000) Invalidate(); else Close(); }
 int start = Environment.TickCount; }
"@
$h=New-Object H; [Windows.Forms.Application]::Run($h); if (-not $env:LAB_QUIET) { "redraws a second: " + [math]::Round($h.n / 12) | Out-File -Encoding utf8 \\tsclient\lab\out.txt; "done" | Out-File -Append -Encoding utf8 \\tsclient\lab\out.txt }
