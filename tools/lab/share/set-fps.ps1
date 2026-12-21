# Sets DWMFRAMEINTERVAL to the number in \\tsclient\lab\fps.txt, as administrator (the lab clicks Yes); Windows reads it when it starts.
$o='\\tsclient\lab\out.txt'; $n=(Get-Content \\tsclient\lab\fps.txt).Trim()
$p = Start-Process reg.exe -Verb RunAs -Wait -PassThru -ArgumentList "add `"HKLM\SYSTEM\CurrentControlSet\Control\Terminal Server\WinStations`" /v DWMFRAMEINTERVAL /t REG_DWORD /d $n /f"
"reg exit " + $p.ExitCode | Out-File -Encoding utf8 $o
"now " + (Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control\Terminal Server\WinStations').DWMFRAMEINTERVAL | Out-File -Append -Encoding utf8 $o
'done' | Out-File -Append -Encoding utf8 $o
