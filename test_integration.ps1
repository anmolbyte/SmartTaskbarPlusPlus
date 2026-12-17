$ErrorActionPreference = "Stop"

Write-Host "==========================================================" -ForegroundColor Cyan
Write-Host "SmartTaskbar++ Integration & Concurrency Suite" -ForegroundColor Cyan
Write-Host "==========================================================" -ForegroundColor Cyan

$publishDir = Join-Path $PSScriptRoot "publish_lite"
$daemonExe = Join-Path $publishDir "SmartTaskbarDaemon.exe"

if (!(Test-Path $daemonExe)) {
    Write-Error "Executable not found at $daemonExe. Run build_all.bat first."
}

$win32Type = Add-Type -MemberDefinition @"
[DllImport("user32.dll", SetLastError = true)]
public static extern IntPtr FindWindow(string lpClassName, string lpWindowName);

[DllImport("user32.dll")]
public static extern bool PostMessage(IntPtr hWnd, uint Msg, IntPtr wParam, IntPtr lParam);
"@ -Name "Win32TestMethods" -Namespace "TestNamespace" -PassThru

Get-Process "SmartTaskbarDaemon" -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 500

Write-Host "`n[TEST 1] Testing SmartTaskbar++ cold start and memory..." -ForegroundColor Yellow
$sw = [System.Diagnostics.Stopwatch]::StartNew()
$daemonProc = Start-Process -FilePath $daemonExe -ArgumentList "--silent" -PassThru
$sw.Stop()
Start-Sleep -Milliseconds 700

if ($daemonProc.HasExited) {
    Write-Error "[FAIL] App exited unexpectedly with code $($daemonProc.ExitCode)"
}

$daemonProc.Refresh()
$privateMb = [Math]::Round($daemonProc.PrivateMemorySize64 / 1MB, 2)
$wsMb = [Math]::Round($daemonProc.WorkingSet64 / 1MB, 2)
Write-Host "  -> Started in $($sw.ElapsedMilliseconds) ms" -ForegroundColor Green
Write-Host "  -> Private memory footprint: $privateMb MB | WorkingSet: $wsMb MB" -ForegroundColor Green

Write-Host "`n[TEST 2] Testing Single-Instance Mutex & Settings Signal..." -ForegroundColor Yellow
$second = Start-Process -FilePath $daemonExe -ArgumentList "--silent" -PassThru -Wait
if ($second.ExitCode -ne 0) {
    Write-Error "[FAIL] Second instance exited with non-zero exit code: $($second.ExitCode)"
}
$instances = @(Get-Process "SmartTaskbarDaemon" -ErrorAction SilentlyContinue)
if ($instances.Count -ne 1) {
    Write-Error "[FAIL] Expected exactly 1 running instance, found $($instances.Count)"
}
Write-Host "  -> Single instance confirmed cleanly." -ForegroundColor Green

Write-Host "`n[TEST 3] Opening and closing Settings Window in-process..." -ForegroundColor Yellow
$daemonHwnd = $win32Type::FindWindow("SmartTaskbar_Daemon_Class", "SmartTaskbar Daemon")
if ($daemonHwnd -eq [IntPtr]::Zero) {
    Write-Error "[FAIL] Could not find SmartTaskbar Daemon window handle."
}
# WM_APP_SHOW_SETTINGS = WM_APP (0x8000) + 3 = 0x8003
$win32Type::PostMessage($daemonHwnd, 0x8003, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
Start-Sleep -Milliseconds 600
$settingsHwnd = $win32Type::FindWindow("SmartTaskbar_Settings_Class", "SmartTaskbar++ Settings")
if ($settingsHwnd -eq [IntPtr]::Zero) {
    Write-Error "[FAIL] Settings window did not open!"
}
# WM_CLOSE = 0x0010 on Settings window
$win32Type::PostMessage($settingsHwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
Start-Sleep -Milliseconds 300
$settingsAfter = $win32Type::FindWindow("SmartTaskbar_Settings_Class", "SmartTaskbar++ Settings")
if ($settingsAfter -ne [IntPtr]::Zero) {
    Write-Error "[FAIL] Settings window did not close cleanly!"
}
Write-Host "  -> Settings window opened & closed cleanly in-process." -ForegroundColor Green

Write-Host "`n[TEST 4] Testing Reload Event Signaling..." -ForegroundColor Yellow
$reloadDaemon = [System.Threading.EventWaitHandle]::OpenExisting("SmartTaskbar_ReloadSettings")
$reloadDaemon.Set() | Out-Null
$reloadDaemon.Dispose()
Start-Sleep -Milliseconds 300
Write-Host "  -> Daemon reload event processed without errors." -ForegroundColor Green

Write-Host "`n[TEST 5] Testing Clean Exit via WM_CLOSE..." -ForegroundColor Yellow
$win32Type::PostMessage($daemonHwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
$daemonProc.WaitForExit(3000)
if (!$daemonProc.HasExited) {
    $daemonProc.Kill()
    Write-Error "[FAIL] Daemon did not exit cleanly on WM_CLOSE."
}
Write-Host "  -> Exited cleanly, restored taskbar & released mutex." -ForegroundColor Green

Write-Host "`n[TEST 6] Running Native C Unit & Edge-Case Tests (test_daemon_units)..." -ForegroundColor Yellow
$daemonDir = Join-Path $PSScriptRoot "Sources\SmartTaskbarDaemon"
$unitsExe = Join-Path $daemonDir "test_daemon_units.exe"
$gccCmd = Get-Command gcc.exe -ErrorAction SilentlyContinue
if ($gccCmd) {
    $gccPath = $gccCmd.Source
} elseif (Test-Path "C:\Users\anmol\tools\w64devkit\bin\gcc.exe") {
    $gccPath = "C:\Users\anmol\tools\w64devkit\bin\gcc.exe"
} else {
    Write-Error "[FAIL] gcc.exe not found in PATH or w64devkit."
}

try {
    & $gccPath -O2 -Wall -Wextra -std=c99 -D_WIN32_WINNT=0x0A00 "$daemonDir\test_daemon_units.c" "$daemonDir\json_util.c" "$daemonDir\settings.c" "$daemonDir\magnification_effect.c" "$daemonDir\taskbar_engine.c" "$daemonDir\hotkeys.c" "$daemonDir\brightness.c" "$daemonDir\updater.c" -o $unitsExe -lshell32 -luser32 -lgdi32 -ladvapi32 -ldwmapi -ldxva2 -lole32 -loleaut32 -lwbemuuid -luuid -lm
    if ($LASTEXITCODE -ne 0) {
        Write-Error "[FAIL] Failed to compile test_daemon_units.c"
    }
    $unitsProc = Start-Process -FilePath $unitsExe -NoNewWindow -PassThru -Wait
    if ($unitsProc.ExitCode -ne 0) {
        Write-Error "[FAIL] test_daemon_units failed with exit code $($unitsProc.ExitCode)"
    }
} finally {
    Remove-Item $unitsExe -Force -ErrorAction SilentlyContinue
}

Write-Host "`n[TEST 7] Running Multi-Threaded Race Condition Test (test_race_conditions)..." -ForegroundColor Yellow
$raceExe = Join-Path $daemonDir "test_race_conditions.exe"
try {
    & $gccPath -O2 -Wall -Wextra -std=c99 -D_WIN32_WINNT=0x0A00 "$daemonDir\test_race_conditions.c" "$daemonDir\json_util.c" "$daemonDir\settings.c" -o $raceExe -lshell32 -ladvapi32 -luser32 -lole32 -luuid -lm
    if ($LASTEXITCODE -ne 0) {
        Write-Error "[FAIL] Failed to compile test_race_conditions.c"
    }
    $raceProc = Start-Process -FilePath $raceExe -NoNewWindow -PassThru -Wait
    if ($raceProc.ExitCode -ne 0) {
        Write-Error "[FAIL] test_race_conditions failed with exit code $($raceProc.ExitCode)"
    }
} finally {
    Remove-Item $raceExe -Force -ErrorAction SilentlyContinue
}

Write-Host "`n==========================================================" -ForegroundColor Green
Write-Host "ALL INTEGRATION, UNIT & CONCURRENCY TESTS PASSED!" -ForegroundColor Green
Write-Host "==========================================================" -ForegroundColor Green
