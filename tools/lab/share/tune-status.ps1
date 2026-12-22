# What the helper's tuning changed (read only): its marks, the power plan, a service, animations, lsw-capture.exe.
$o='\\tsclient\lab\out.txt'
trap { "error: $_" | Out-File -Append -Encoding utf8 \\tsclient\lab\out.txt; continue }
$m = Get-ItemProperty 'HKLM:\SOFTWARE\WingOS' -EA 0; $u = Get-ItemProperty 'HKCU:\Software\WingOS' -EA 0
Add-Type -Namespace L -Name S -MemberDefinition '[DllImport("user32.dll")] public static extern bool SystemParametersInfo(uint a, uint b, ref bool c, uint d);'
$menu = $false; [void][L.S]::SystemParametersInfo(0x1002, 0, [ref]$menu, 0); $client = $false; [void][L.S]::SystemParametersInfo(0x1042, 0, [ref]$client, 0)
$dir = Split-Path ((Get-ItemProperty 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run' -EA 0).'WingOS lsw-bridge' -replace '"','') -EA 0
@("TunedMachine=$($m.TunedMachine) AskedTune=$($u.AskedTune) TunedUser=$($u.TunedUser)",
  "power: " + (powercfg /getactivescheme),
  "SysMain: " + (Get-Service SysMain -EA 0).StartType + " WSearch: " + (Get-Service WSearch -EA 0).StartType,
  "DWMFRAMEINTERVAL=" + (Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control\Terminal Server\WinStations' -EA 0).DWMFRAMEINTERVAL,
  "menu animation=$menu client area animation=$client",
  "helper folder: $dir; lsw-capture.exe there: " + (Test-Path (Join-Path "$dir" 'lsw-capture.exe')), 'done') | Out-File -Encoding utf8 $o
