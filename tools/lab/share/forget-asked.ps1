# Forgets that the helper asked about sixty pictures a second (no administrator needed).
Remove-ItemProperty 'HKCU:\Software\WingOS' -Name AskedSixtyPictures -EA 0
'done' | Out-File -Encoding utf8 '\\tsclient\lab\out.txt'
