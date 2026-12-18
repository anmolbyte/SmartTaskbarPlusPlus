@echo off
setlocal

echo ========================================================
echo Building SmartTaskbar++
echo ========================================================
echo.

set OUTPUT_DIR=%~1
if "%OUTPUT_DIR%"=="" set OUTPUT_DIR=.
if not exist "%OUTPUT_DIR%" mkdir "%OUTPUT_DIR%"

set C_SRCS=main.c json_util.c settings.c magnification_effect.c taskbar_engine.c tray.c brightness.c flyout.c hotkeys.c updater.c settings_ui.c ui_common.c

REM Sync compile-time version from latest vX.Y.Z git tag when building inside a repo
set VER_DEFINES=
set VER_GCC_DEFINES=
where git.exe >nul 2>&1
if %ERRORLEVEL% EQU 0 (
    for /f "delims=" %%T in ('git describe --tags --abbrev^=0 2^>nul') do set GIT_TAG=%%T
)
if defined GIT_TAG (
    if /i "%GIT_TAG:~0,1%"=="v" set GIT_TAG=%GIT_TAG:~1%
)
if defined GIT_TAG (
    echo %GIT_TAG%| findstr /C:"-" >nul 2>&1
    if %ERRORLEVEL% NEQ 0 (
        echo %GIT_TAG%| findstr /R "^[0-9][0-9]*\.[0-9][0-9]*\.[0-9][0-9]*$" >nul 2>&1
        if %ERRORLEVEL% EQU 0 (
            for /f "tokens=1,2,3 delims=." %%a in ("%GIT_TAG%") do (
                set VER_DEFINES=/DAPP_VER_MAJ=%%a /DAPP_VER_MIN=%%b /DAPP_VER_PAT=%%c
                set VER_GCC_DEFINES=-DAPP_VER_MAJ=%%a -DAPP_VER_MIN=%%b -DAPP_VER_PAT=%%c
            )
        )
    )
)

REM Check for MSVC cl.exe
where cl.exe >nul 2>&1
if %ERRORLEVEL% EQU 0 goto BUILD_MSVC

REM Check for GCC
where gcc.exe >nul 2>&1
if %ERRORLEVEL% EQU 0 goto BUILD_GCC_SYSTEM

if exist "C:\Users\anmol\tools\w64devkit\bin\gcc.exe" goto BUILD_GCC_W64DEVKIT

echo [ERROR] Neither MSVC (cl.exe) nor GCC (gcc.exe) was found.
exit /b 1

:BUILD_MSVC
echo [INFO] Detected MSVC compiler (cl.exe). Compiling with MSVC...
rc.exe /nologo /fo daemon.res daemon.rc
if %ERRORLEVEL% NEQ 0 (
    echo [ERROR] Resource compilation failed.
    exit /b 1
)
cl.exe /nologo /Os /GL /DNDEBUG /W3 /D_CRT_SECURE_NO_WARNINGS /D_WIN32_WINNT=0x0A00 %VER_DEFINES% /Fe:"%OUTPUT_DIR%\SmartTaskbarDaemon.exe" %C_SRCS% daemon.res user32.lib shell32.lib gdi32.lib advapi32.lib dwmapi.lib dxva2.lib comctl32.lib comdlg32.lib ole32.lib oleaut32.lib wbemuuid.lib uuid.lib /link /LTCG /OPT:REF /OPT:ICF /STACK:2097152 /SUBSYSTEM:WINDOWS
if %ERRORLEVEL% NEQ 0 (
    echo [ERROR] MSVC build failed.
    exit /b 1
)
del /f /q daemon.res *.obj >nul 2>&1
echo [SUCCESS] SmartTaskbarDaemon.exe built successfully with MSVC!
exit /b 0

:BUILD_GCC_SYSTEM
set GCC_CMD=gcc.exe
set WINDRES_CMD=windres.exe
goto DO_GCC_BUILD

:BUILD_GCC_W64DEVKIT
set GCC_CMD=C:\Users\anmol\tools\w64devkit\bin\gcc.exe
set WINDRES_CMD=C:\Users\anmol\tools\w64devkit\bin\windres.exe
goto DO_GCC_BUILD

:DO_GCC_BUILD
echo [INFO] Compiling resources with %WINDRES_CMD%...
"%WINDRES_CMD%" -i daemon.rc -o daemon.res.o
if %ERRORLEVEL% NEQ 0 (
    echo [ERROR] Resource compilation failed.
    exit /b 1
)

echo [INFO] Compiling SmartTaskbar++ with %GCC_CMD%...
set GCC_LTO_FLAG=
echo int _flt_chk(void){return 0;} | "%GCC_CMD%" -x c -flto -c - -o nul >nul 2>&1
if %ERRORLEVEL% EQU 0 set GCC_LTO_FLAG=-flto
"%GCC_CMD%" -Os -DNDEBUG %GCC_LTO_FLAG% -ffunction-sections -fdata-sections -s -Wall -Wextra -std=c99 -D_WIN32_WINNT=0x0A00 %VER_GCC_DEFINES% %C_SRCS% daemon.res.o -o "%OUTPUT_DIR%\SmartTaskbarDaemon.exe" -mwindows -Wl,--gc-sections -lshell32 -luser32 -lgdi32 -ladvapi32 -ldwmapi -ldxva2 -lcomctl32 -lole32 -loleaut32 -lwbemuuid -luuid -lm
if %ERRORLEVEL% NEQ 0 (
    echo [ERROR] GCC compilation failed.
    exit /b 1
)

del /f /q daemon.res.o >nul 2>&1
echo.
echo [SUCCESS] SmartTaskbarDaemon.exe built successfully with GCC!
exit /b 0
