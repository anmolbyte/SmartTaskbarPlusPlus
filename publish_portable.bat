@echo off
echo Building SmartTaskbar++ Portable (Pure C Win32 Single File)...
echo.

call build_all.bat publish
if %ERRORLEVEL% EQU 0 (
    echo.
    echo Success! Output is at: %CD%\publish\SmartTaskbarDaemon.exe
) else (
    echo.
    echo Build failed. Please check the error messages above.
)
pause
