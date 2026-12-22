# Removes DWMFRAMEINTERVAL (as administrator: the lab clicks Yes) and the helper's "asked" mark, to test asking again.
$o='\\tsclient\lab\out.txt'
Remove-ItemProperty 'HKCU:\Software\WingOS' -Name AskedSixtyPictures -EA 0
$p = Start-Process reg.exe -Verb RunAs -Wait -PassThru -ArgumentList 'delete "HKLM\SYSTEM\CurrentControlSet\Control\Terminal Server\WinStations" /v DWMFRAMEINTERVAL /f'
"reg exit " + $p.ExitCode | Out-File -Encoding utf8 $o
"now [" + (Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control\Terminal Server\WinStations' -EA 0).DWMFRAMEINTERVAL + "]" | Out-File -Append -Encoding utf8 $o
'done' | Out-File -Append -Encoding utf8 $o
