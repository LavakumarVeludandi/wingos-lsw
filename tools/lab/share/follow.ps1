# A window titled lsw-lab that paints a black 16 px square where the mouse is: how far the square trails the
# mouse in the pictures Linux shows is the whole delay, from moving the mouse to seeing Windows answer.
Add-Type -ReferencedAssemblies System.Windows.Forms,System.Drawing @"
using System; using System.Drawing; using System.Windows.Forms;
public class F : Form { Point at = new Point(-100, -100);
 public F() { Text="lsw-lab"; BackColor=Color.White; DoubleBuffered=true; StartPosition=FormStartPosition.Manual; Bounds=new Rectangle(100,100,900,600); }
 protected override void OnMouseMove(MouseEventArgs e) { Invalidate(new Rectangle(at.X-8,at.Y-8,16,16)); at=e.Location; Invalidate(new Rectangle(at.X-8,at.Y-8,16,16)); }
 protected override void OnPaint(PaintEventArgs e) { e.Graphics.FillRectangle(Brushes.Black, at.X-8, at.Y-8, 16, 16); } }
"@
$f=New-Object F; $t=New-Object Windows.Forms.Timer; $t.Interval=500; $t.Add_Tick({ if (Test-Path \\tsclient\lab\stop.txt) { $f.Close() } }); $t.Start(); [Windows.Forms.Application]::Run($f); 'done' | Out-File -Encoding utf8 \\tsclient\lab\out.txt
