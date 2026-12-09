@echo off
rem Huawei B535 USB-boot (12d1:1443): Windows fails with "Device Descriptor Request Failed"
rem because the ROM reports USB 2.10 without a BOS descriptor. This tells Windows to skip
rem the BOS query for this one device only.
net session >nul 2>&1
if errorlevel 1 (
  powershell -NoProfile -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
  exit /b
)
reg add "HKLM\SYSTEM\CurrentControlSet\Control\usbflags\12D114430001" /v SkipBOSDescriptorQuery /t REG_DWORD /d 1 /f
reg add "HKLM\SYSTEM\CurrentControlSet\Control\usbflags\12D136DD0001" /v SkipBOSDescriptorQuery /t REG_DWORD /d 1 /f
if errorlevel 1 (
  echo Oshibka: ne udalos zapisat parametr.
) else (
  echo Gotovo. Vytashchite USB-kabel routera iz PK i vstavte obratno.
)
pause
