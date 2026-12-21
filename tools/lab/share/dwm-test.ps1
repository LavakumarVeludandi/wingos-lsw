# Runs dwm-test.exe (built from tools/lab/dwm-test.cpp) on Notepad: can DWM's own picture of a window be had?
$o='\\tsclient\lab\out.txt'
Start-Process notepad.exe
Start-Sleep 6
$r = & '\\tsclient\lab\dwm-test.exe' 'Notepad' 2>&1
($r -join "`n") | Out-File -Encoding utf8 $o
Get-Process Notepad -EA 0 | Stop-Process -Force -EA 0
'done' | Out-File -Append -Encoding utf8 $o
