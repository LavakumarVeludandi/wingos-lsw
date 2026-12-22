# Opens the lab's own lab-deck.pptx in PowerPoint (copied to TEMP first, as from a disk) for 60 s, then
# closes that PowerPoint. Does nothing when PowerPoint runs already: that one could hold someone's work.
$o='\\tsclient\lab\out.txt'
if (Get-Process POWERPNT -EA 0) { 'PowerPoint runs already: not touched' | Out-File -Encoding utf8 $o; 'done' | Out-File -Append -Encoding utf8 $o; exit }
$f = Join-Path $env:TEMP 'lab-deck.pptx'; Copy-Item \\tsclient\lab\lab-deck.pptx $f -Force
$exe = (Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\App Paths\powerpnt.exe').'(default)'
$p = Start-Process $exe -ArgumentList "`"$f`"" -PassThru
Start-Sleep 60
"opened " + $p.Id | Out-File -Encoding utf8 $o
Stop-Process -Id $p.Id -EA 0; Start-Sleep 2; Remove-Item $f -EA 0
'done' | Out-File -Append -Encoding utf8 $o
