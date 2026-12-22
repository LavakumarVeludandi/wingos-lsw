# Opens a red page in Edge and leaves it 60 s, for a screenshot from Linux.
$o='\\tsclient\lab\out.txt'
Start-Process 'C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe' -ArgumentList '--no-first-run','--new-window','data:text/html,<title>lsw-lab</title><body style="background:%23e02020"><h1>lsw</h1></body>'
Start-Sleep 60
Get-Process msedge -EA 0 | Stop-Process -Force -EA 0
'done' | Out-File -Encoding utf8 $o
