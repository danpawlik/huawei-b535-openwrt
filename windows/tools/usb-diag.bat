@echo off
cd /d "%~dp0"
..\runtime\python.exe usb-diag.py > usb-diag.txt 2>&1
type usb-diag.txt
echo.
echo Rezultat sohranen v usb-diag.txt
pause
