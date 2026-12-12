@echo off
title ParkRT - Servidor Web e Ponte Serial
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0ponte_serial.ps1" %*
pause
