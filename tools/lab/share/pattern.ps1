# A window whose client area has a red top and bottom and blue sides, 8 px each, on green: any other colour at its edge is not Windows' drawing.
Add-Type -ReferencedAssemblies System.Windows.Forms,System.Drawing @"
using System; using System.Drawing; using System.Windows.Forms;
public class P : Form { public P() { Text="lsw-lab"; SetStyle(ControlStyles.AllPaintingInWmPaint|ControlStyles.UserPaint|ControlStyles.OptimizedDoubleBuffer|ControlStyles.ResizeRedraw,true); StartPosition=FormStartPosition.Manual; Bounds=new Rectangle(200,150,700,500); }
 protected override void OnPaint(PaintEventArgs e) { var g=e.Graphics; int w=ClientSize.Width,h=ClientSize.Height; g.Clear(Color.FromArgb(0,200,0));
  for (int x=0;x<w;x+=40) g.DrawLine(Pens.White,x,0,x,h); for (int y=0;y<h;y+=40) g.DrawLine(Pens.White,0,y,w,y);
  g.FillRectangle(Brushes.Red,0,0,w,8); g.FillRectangle(Brushes.Red,0,h-8,w,8); g.FillRectangle(Brushes.Blue,0,0,8,h); g.FillRectangle(Brushes.Blue,w-8,0,8,h); g.DrawString(w+"x"+h,Font,Brushes.Black,60,60); } }
"@
[Windows.Forms.Application]::EnableVisualStyles(); $f=New-Object P; $t=New-Object Windows.Forms.Timer; $t.Interval=500; $t.Add_Tick({ if (Test-Path \\tsclient\lab\stop.txt) { $f.Close() } }); $t.Start(); [Windows.Forms.Application]::Run($f); 'done' | Out-File -Encoding utf8 \\tsclient\lab\out.txt
