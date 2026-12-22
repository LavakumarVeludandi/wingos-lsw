# Lists PowerPoint processes (read only).
$o='\\tsclient\lab\out.txt'
"powerpnt: " + @(Get-Process POWERPNT -EA 0).Count | Out-File -Encoding utf8 $o
'done' | Out-File -Append -Encoding utf8 $o
