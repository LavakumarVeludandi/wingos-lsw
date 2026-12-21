$k='HKLM:\SYSTEM\CurrentControlSet\Control\Terminal Server\WinStations'
"DWMFRAMEINTERVAL=" + (Get-ItemProperty $k -Name DWMFRAMEINTERVAL -EA 0).DWMFRAMEINTERVAL | Out-File -Encoding utf8 \\tsclient\lab\out.txt
"session started " + (Get-Process -Id $PID).StartTime + ", logon " + ((Get-CimInstance Win32_LogonSession -EA 0 | Sort StartTime | Select -Last 1).StartTime) | Out-File -Append -Encoding utf8 \\tsclient\lab\out.txt
"done" | Out-File -Append -Encoding utf8 \\tsclient\lab\out.txt
