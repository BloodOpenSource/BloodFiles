@echo off
rem Build BloodFiles for Windows (console + GUI exe, portable zip, Inno Setup installer).
setlocal
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0build-windows.ps1" %*
if errorlevel 1 exit /b %errorlevel%
endlocal
