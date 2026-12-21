# spin.ps1 in a process of its own, with Windows' busiest processes measured meanwhile.
$o='\\tsclient\lab\out.txt'
try {
  Start-Process powershell.exe -ArgumentList '-NoProfile -STA -WindowStyle Hidden -ExecutionPolicy Bypass -File \\tsclient\lab\spin.ps1'
  Start-Sleep 3
  $a = @{}; Get-Process | % { $a[$_.Id] = $_.TotalProcessorTime.TotalSeconds }
  $t0 = Get-Date; Start-Sleep 4; $s = ((Get-Date) - $t0).TotalSeconds
  $rows = Get-Process | % { if ($a.ContainsKey($_.Id)) { [pscustomobject]@{Name=$_.Name; Pct=[math]::Round(($_.TotalProcessorTime.TotalSeconds - $a[$_.Id]) / $s * 100)} } }
  ($rows | Sort Pct -Desc | Select -First 8 | % { "$($_.Name) $($_.Pct)% of one core" }) -join "`n" | Out-File -Encoding utf8 $o
  "cores: $env:NUMBER_OF_PROCESSORS" | Out-File -Append -Encoding utf8 $o
} catch { "error: $_" | Out-File -Append -Encoding utf8 $o }
Start-Sleep 3; 'done' | Out-File -Append -Encoding utf8 $o
