@echo off
setlocal

echo ========================================================
echo Building SmartTaskbar++
echo   Output: SmartTaskbarDaemon.exe (Unified Daemon + UI)
echo ========================================================
echo.

set OUTPUT_PATH=%~1
if "%OUTPUT_PATH%"=="" set OUTPUT_PATH=publish_lite

if not exist "%OUTPUT_PATH%" mkdir "%OUTPUT_PATH%"
for %%I in ("%OUTPUT_PATH%") do set "ABS_OUTPUT_PATH=%%~fI"

pushd Sources\SmartTaskbarDaemon
call build_daemon.bat "%ABS_OUTPUT_PATH%"
set DAEMON_RESULT=%ERRORLEVEL%
popd

if %DAEMON_RESULT% NEQ 0 (
    echo [ERROR] Build failed with error code %DAEMON_RESULT%.
    exit /b %DAEMON_RESULT%
)

if exist "%OUTPUT_PATH%\SmartTaskbarSettings.exe" del /f /q "%OUTPUT_PATH%\SmartTaskbarSettings.exe" >nul 2>&1

echo.
echo ========================================================
echo [SUCCESS] SmartTaskbar++ Built Successfully!
echo Output: %ABS_OUTPUT_PATH%\SmartTaskbarDaemon.exe
echo ========================================================
exit /b 0
