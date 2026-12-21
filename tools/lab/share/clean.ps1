# Ends every lab window left running (title lsw-lab) and every lab script but this one.
$o='\\tsclient\lab\out.txt'
$left = Get-Process powershell -EA 0 | ? { $_.Id -ne $PID -and $_.MainWindowTitle -eq 'lsw-lab' }
"ending " + @($left).Count + " lab windows" | Out-File -Encoding utf8 $o
$left | Stop-Process -Force -EA 0
Get-CimInstance Win32_Process -Filter "Name='powershell.exe'" | ? { $_.ProcessId -ne $PID -and $_.CommandLine -like '*tsclient\lab*' } | % { Stop-Process -Id $_.ProcessId -Force -EA 0; "ended " + $_.CommandLine.Substring(0, [math]::Min(90, $_.CommandLine.Length)) | Out-File -Append -Encoding utf8 $o }
'done' | Out-File -Append -Encoding utf8 $o
