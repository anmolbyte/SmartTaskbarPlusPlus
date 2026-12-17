@echo off
:: Batch script to replace the installed SmartTaskbar++ binary with the local test build
echo Stopping running SmartTaskbar instances...
taskkill /F /IM SmartTaskbar* >nul 2>&1
timeout /t 1 /nobreak >nul

echo Copying newly built binary to C:\Program Files (x86)\SmartTaskbar++...
copy /y "publish_lite\SmartTaskbarDaemon.exe" "C:\Program Files (x86)\SmartTaskbar++\SmartTaskbarDaemon.exe"
set COPY_ERR=%ERRORLEVEL%
if exist "C:\Program Files (x86)\SmartTaskbar++\SmartTaskbarSettings.exe" del /f /q "C:\Program Files (x86)\SmartTaskbar++\SmartTaskbarSettings.exe" >nul 2>&1

if %COPY_ERR% EQU 0 (
    echo [SUCCESS] Replaced installed binary successfully!
    echo Starting updated SmartTaskbar++...
    start "" "C:\Program Files (x86)\SmartTaskbar++\SmartTaskbarDaemon.exe"
) else (
    echo [ERROR] Failed to copy files. Please right-click this script and select 'Run as administrator'.
    pause
)
