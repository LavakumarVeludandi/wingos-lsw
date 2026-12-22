# Which browsers and Office apps this Windows has, and what Edge windows there are.
$o='\\tsclient\lab\out.txt'
@('C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe','C:\Program Files\Microsoft\Edge\Application\msedge.exe') | % { "$_ " + (Test-Path $_) } | Out-File -Encoding utf8 $o
"msedge on PATH: " + [bool](Get-Command msedge.exe -EA 0) | Out-File -Append -Encoding utf8 $o
"msedge running: " + @(Get-Process msedge -EA 0).Count | Out-File -Append -Encoding utf8 $o
'done' | Out-File -Append -Encoding utf8 $o
