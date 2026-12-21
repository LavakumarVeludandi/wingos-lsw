# Runs heavy.ps1 and lists the processes using the most CPU meanwhile (100 = one whole core).
$o='\\tsclient\lab\out.txt'
$h = Start-Process powershell -PassThru -ArgumentList '-NoProfile','-STA','-ExecutionPolicy','Bypass','-Command','$env:LAB_QUIET=1; & \\tsclient\lab\heavy.ps1'
Start-Sleep 4
$c = Get-Counter '\Process(*)\% Processor Time' -SampleInterval 2 -MaxSamples 3 -EA 0
$c.CounterSamples | Group InstanceName | % { [pscustomobject]@{ n = $_.Name; c = [math]::Round(($_.Group | Measure CookedValue -Average).Average) } } | ? { $_.n -notin '_total','idle' } | Sort c -Descending | Select -First 10 | % { "$($_.n): $($_.c)" } | Out-File -Encoding utf8 $o
$h.WaitForExit(); 'done' | Out-File -Append -Encoding utf8 $o
