# Lets the helper ask for its tuning again (the user's own flag only).
reg delete 'HKCU\Software\WingOS' /v AskedTune /f | Out-Null
'done' | Out-File -Encoding utf8 '\\tsclient\lab\out.txt'
