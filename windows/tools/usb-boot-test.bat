@echo off
cd /d "%~dp0"
..\runtime\python.exe usb-boot-test.py > usb-boot-test.txt 2>&1
type usb-boot-test.txt
pause
