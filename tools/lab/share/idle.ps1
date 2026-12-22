# Keeps the session open a minute (for prompts that come later).
Start-Sleep 60
'done' | Out-File -Encoding utf8 '\\tsclient\lab\out.txt'
