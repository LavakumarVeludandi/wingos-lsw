# Opens Windows' Clock (its stopwatch is the test) and keeps the session a minute.
Start-Process 'shell:AppsFolder\Microsoft.WindowsAlarms_8wekyb3d8bbwe!App'
Start-Sleep 60
'done' | Out-File -Encoding utf8 '\\tsclient\lab\out.txt'
