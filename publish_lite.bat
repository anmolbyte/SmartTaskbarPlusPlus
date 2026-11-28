@echo off
echo Building SmartTaskbar++ Pure Win32 Executable (No .NET Required)...
echo.

call build_all.bat publish_lite
if %ERRORLEVEL% EQU 0 (
    echo.
    echo Success! Output is at: %CD%\publish_lite\SmartTaskbarDaemon.exe
) else (
    echo.
    echo Build failed. Please check the error messages above.
)
pause
