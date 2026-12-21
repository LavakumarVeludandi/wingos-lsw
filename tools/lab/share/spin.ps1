# A window titled lsw-lab that redraws itself without end (each paint asks for the next), for 12 seconds:
# how many pictures a second Windows sends with no input at all.
Add-Type -ReferencedAssemblies System.Windows.Forms,System.Drawing @"
using System; using System.Drawing; using System.Windows.Forms;
public class S : Form { public int n = 0;
 public S() { Text="lsw-lab"; BackColor=Color.White; DoubleBuffered=true; StartPosition=FormStartPosition.Manual; Bounds=new Rectangle(100,100,900,600); }
 protected override void OnPaint(PaintEventArgs e) { n++; e.Graphics.FillRectangle(Brushes.Black, n * 7 % 800, 200, 40, 40); if (Environment.TickCount - start < 12000) Invalidate(); else Close(); }
 int start = Environment.TickCount; }
"@
$f=New-Object S; [Windows.Forms.Application]::Run($f); if (-not $env:LAB_QUIET) { "redraws a second: " + [math]::Round($f.n / 12) | Out-File -Encoding utf8 \\tsclient\lab\out.txt; "done" | Out-File -Append -Encoding utf8 \\tsclient\lab\out.txt }
