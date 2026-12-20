@echo off
rem WingOS - Linux Subsystem for Windows: lets this Windows show its apps on
rem Linux. Run as administrator, once. Needs Windows Pro, Enterprise or
rem Education (Windows Home has no Remote Desktop).
rem lsw runs it by itself in the Windows it installs.

if /i "%~1"=="/quiet" goto setup
fltmc >nul 2>&1 || (
    powershell -NoProfile -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
    exit /b
)

:setup
set ok=1
set ts=HKLM\SYSTEM\CurrentControlSet\Control\Terminal Server
set policy=HKLM\SOFTWARE\Policies\Microsoft\Windows NT\Terminal Services

rem Any program may be opened as a window of its own (RemoteApp).
reg add "HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Terminal Server\TSAppAllowList" /v fDisabledAllowList /t REG_DWORD /d 1 /f >nul || set ok=0
reg add "%policy%" /v fAllowUnlistedRemotePrograms /t REG_DWORD /d 1 /f >nul || set ok=0
rem The session shows Linux's time zone.
reg add "%policy%" /v fEnableTimeZoneRedirection /t REG_DWORD /d 1 /f >nul || set ok=0
rem Sixty pictures a second, not thirty (from Windows' next start).
reg add "%ts%\WinStations" /v DWMFRAMEINTERVAL /t REG_DWORD /d 15 /f >nul
rem Windows 11's snap bar has no place in single windows.
reg add "HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced" /v EnableSnapBar /t REG_DWORD /d 0 /f >nul

rem Sign in before a session starts (NLA). Before Remote Desktop is turned on,
rem and without it, it isn't. In a Windows lsw installs, Remote Desktop is on
rem already and lsw takes this as the sign that setup is done.
if %ok%==1 reg add "%ts%\WinStations\RDP-Tcp" /v UserAuthentication /t REG_DWORD /d 1 /f >nul || set ok=0

rem Remote Desktop on, through the firewall (the group's name is the same in
rem every language).
if %ok%==1 (
    reg add "%ts%" /v fDenyTSConnections /t REG_DWORD /d 0 /f >nul || set ok=0
    netsh advfirewall firewall set rule group="@FirewallAPI.dll,-28752" new enable=Yes >nul || set ok=0
)

if /i "%~1"=="/quiet" exit /b
echo.
if %ok%==1 (
    echo Done. On Linux, add this PC in Windows Apps with this address:
    echo.
    echo     %COMPUTERNAME%
    for /f "tokens=2 delims=:" %%a in ('ipconfig ^| findstr /c:"IPv4"') do echo    %%a
) else (
    echo Something could not be changed. Run this file as administrator.
)
echo.
pause
