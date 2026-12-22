# Snap layouts on the maximise button: \\tsclient\lab\snap.txt says off, arrange-off, on or keep; then Clock for a minute.
$v = [string](Get-Content '\\tsclient\lab\snap.txt' -EA 0)
$k = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced'
Add-Type -Namespace L -Name W -MemberDefinition @'
[DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr SendMessageTimeout(IntPtr h, uint m, IntPtr w, string l, uint f, uint t, out IntPtr r);
[DllImport("user32.dll")] public static extern bool SystemParametersInfo(uint a, uint b, IntPtr c, uint d);
'@
$r = [IntPtr]::Zero
if ($v -match '^off') { New-ItemProperty $k EnableSnapAssistFlyout -Value 0 -PropertyType DWord -Force | Out-Null }
if ($v -match 'arrange-off') { [void][L.W]::SystemParametersInfo(0x0083, 0, [IntPtr]::Zero, 3) }   # SPI_SETWINARRANGING off
if ($v -match '^on') { Remove-ItemProperty $k EnableSnapAssistFlyout -EA 0; [void][L.W]::SystemParametersInfo(0x0083, 1, [IntPtr]::Zero, 3) }
[void][L.W]::SendMessageTimeout([IntPtr]0xffff, 0x1A, [IntPtr]::Zero, 'TraySettings', 2, 3000, [ref]$r)
"mode=$v flyout=$((Get-ItemProperty $k -EA 0).EnableSnapAssistFlyout)" | Out-File -Encoding utf8 '\\tsclient\lab\snapval.txt'
Start-Process 'shell:AppsFolder\Microsoft.WindowsAlarms_8wekyb3d8bbwe!App'
Start-Sleep 40
'done' | Out-File -Encoding utf8 '\\tsclient\lab\out.txt'
