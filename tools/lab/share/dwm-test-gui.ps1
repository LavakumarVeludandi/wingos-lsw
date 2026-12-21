# dwm-test.ps1 with the test built as a windowed program (-mwindows), as the helper is.
$o='\\tsclient\lab\out.txt'
Start-Process notepad.exe
Start-Sleep 6
Start-Process '\\tsclient\lab\dwm-test-gui.exe' -ArgumentList 'Notepad' -Wait -RedirectStandardOutput "$env:TEMP\gui.txt"; $r = Get-Content "$env:TEMP\gui.txt"
($r -join "`n") | Out-File -Encoding utf8 $o
Get-Process Notepad -EA 0 | Stop-Process -Force -EA 0
'done' | Out-File -Append -Encoding utf8 $o
