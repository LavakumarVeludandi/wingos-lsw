# The last lines of the helper's own log.
$o='\\tsclient\lab\out.txt'
Get-Content (Join-Path $env:TEMP 'lsw-capture.log') -Tail 25 -EA 0 | Out-File -Encoding utf8 $o
'done' | Out-File -Append -Encoding utf8 $o
