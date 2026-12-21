# Runs heavy.ps1, then dwm-rate.exe (DWM's refresh rate and frame counters) while it redraws.
$h = Start-Process powershell -PassThru -ArgumentList '-NoProfile','-STA','-ExecutionPolicy','Bypass','-Command','$env:LAB_QUIET=1; & \\tsclient\lab\heavy.ps1'
Start-Sleep 4
& \\tsclient\lab\dwm-rate.exe
