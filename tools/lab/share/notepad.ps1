# Opens Windows 11's Notepad (drawn with DirectX, like most new apps) for 40 s, for a screenshot from Linux.
$o='\\tsclient\lab\out.txt'
Start-Process notepad.exe
Start-Sleep 40
Get-Process Notepad -EA 0 | Stop-Process -Force -EA 0
'done' | Out-File -Encoding utf8 $o
