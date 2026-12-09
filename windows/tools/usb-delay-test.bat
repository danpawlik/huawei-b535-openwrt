@echo off
cd /d "%~dp0"
..\runtime\python.exe usb-delay-test.py 30 > usb-delay-test.txt 2>&1
type usb-delay-test.txt
pause
