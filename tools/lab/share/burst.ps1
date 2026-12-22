# A window titled lsw-lab that scrolls text quickly for 3 seconds, then stops on a last picture
# with a big STOPPED for 12 seconds: is that last picture what Linux shows?
Add-Type -ReferencedAssemblies System.Windows.Forms,System.Drawing @"
using System; using System.Drawing; using System.Windows.Forms;
public class H : Form { public int n = 0; Font f = new Font("Segoe UI", 11), big = new Font("Segoe UI", 60, FontStyle.Bold); int start = Environment.TickCount;
 public H() { Text="lsw-lab"; BackColor=Color.White; DoubleBuffered=true; StartPosition=FormStartPosition.Manual; Bounds=new Rectangle(60,60,1200,800);
  var t = new Timer(); t.Interval = 15000; t.Tick += (s, e) => Close(); t.Start(); }
 protected override void OnPaint(PaintEventArgs e) { n++; bool moving = Environment.TickCount - start < 3000; int off = n * 6 % 22;
  for (int i = -1; i < 38; i++) e.Graphics.DrawString("Line " + (i + n * 6 / 22) + "  The quick brown fox jumps over the lazy dog, 0123456789", f, Brushes.Black, 10, i * 22 - off);
  if (moving) Invalidate(); else e.Graphics.DrawString("STOPPED " + n, big, Brushes.Red, 200, 300); }
}
"@
[Windows.Forms.Application]::Run((New-Object H))
'done' | Out-File -Encoding utf8 \\tsclient\lab\out.txt
