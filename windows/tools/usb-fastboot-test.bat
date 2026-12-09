@echo off
cd /d "%~dp0"
..\runtime\python.exe usb-fastboot-test.py > usb-fastboot-test.txt 2>&1
type usb-fastboot-test.txt
pause
