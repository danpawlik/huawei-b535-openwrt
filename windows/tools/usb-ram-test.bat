@echo off
net session >nul 2>&1
if errorlevel 1 (
  powershell -NoProfile -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
  exit /b
)
cd /d "%~dp0"
powershell -NoProfile -Command "Get-PnpDevice | Where-Object InstanceId -like 'USB\VID_12D1&PID_36DD*' | Where-Object Present | ForEach-Object { pnputil /restart-device $_.InstanceId }; Start-Sleep 3; Get-PnpDevice | Where-Object InstanceId -like 'USB\VID_12D1&PID_36DD*' | Where-Object Present | Format-Table Status,FriendlyName,InstanceId -AutoSize" > usb-ram-test.txt 2>&1
..\runtime\python.exe usb-ram-test.py >> usb-ram-test.txt 2>&1
type usb-ram-test.txt
pause
