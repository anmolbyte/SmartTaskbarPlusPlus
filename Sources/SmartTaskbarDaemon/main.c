#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <objbase.h>
#include <dbt.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <math.h>
#include "settings.h"
#include "magnification_effect.h"
#include "taskbar_engine.h"
#include "tray.h"
#include "resource.h"
#include "brightness.h"
#include "flyout.h"
#include "hotkeys.h"
#include "settings_ui.h"
#include "updater.h"

#define IDT_ENGINE_TIMER          1
#define IDT_UPDATE_STARTUP_TIMER  2
#define IDT_UPDATE_PERIODIC_TIMER 3
#define IDT_UPDATE_PENDING_TIMER  4
#define IDT_AUTOMATION_TIMER      5
#define IDT_TRANSITION_TIMER      6
#define IDT_DISPLAY_REFRESH_TIMER 7
#define TRANS_TIMER_MS            33
#define TRANS_DEFAULT_STEPS       12

#define ENGINE_FAST_MS            100
#define ENGINE_STEADY_MS          250
#define MAX_LOG_FILE_BYTES        (256 * 1024)

#ifndef WM_WTSSESSION_CHANGE
#define WM_WTSSESSION_CHANGE      0x02B1
#define WTS_SESSION_LOCK          0x7
#define WTS_SESSION_UNLOCK        0x8
#endif
#ifndef NOTIFY_FOR_THIS_SESSION
#define NOTIFY_FOR_THIS_SESSION   0
#endif

static CRITICAL_SECTION g_logCs;
static INIT_ONCE g_logCsOnce = INIT_ONCE_STATIC_INIT;
static wchar_t g_logPath[MAX_PATH] = L"";

static BOOL CALLBACK init_log_cs(PINIT_ONCE InitOnce, PVOID Parameter, PVOID *lpContext) {
    (void)InitOnce; (void)Parameter; (void)lpContext;
    InitializeCriticalSection(&g_logCs);

    wchar_t path[MAX_PATH];
    if (settings_get_path(path, MAX_PATH)) {
        wchar_t *slash = wcsrchr(path, L'\\');
        if (slash) {
            *slash = L'\0';
            if (swprintf(g_logPath, MAX_PATH, L"%ls\\daemon.log", path) < 0) {
                g_logPath[0] = L'\0';
            }
        }
    }
    return TRUE;
}

static void daemon_log_v(const char *fmt, va_list args) {
    InitOnceExecuteOnce(&g_logCsOnce, init_log_cs, NULL, NULL);
    if (!g_logPath[0]) return;

    EnterCriticalSection(&g_logCs);
    const wchar_t *mode = L"a";
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (GetFileAttributesExW(g_logPath, GetFileExInfoStandard, &fad) &&
        (fad.nFileSizeHigh > 0 || fad.nFileSizeLow > MAX_LOG_FILE_BYTES)) {
        mode = L"w";
    }

    FILE *f = _wfopen(g_logPath, mode);
    if (f) {
        SYSTEMTIME st;
        GetLocalTime(&st);
        fprintf(f, "[%02d:%02d:%02d.%03d] ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
        vfprintf(f, fmt, args);
        fprintf(f, "\n");
        fclose(f);
    }
    LeaveCriticalSection(&g_logCs);
}

void daemon_log_error(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    daemon_log_v(fmt, args);
    va_end(args);
}

void daemon_log(const char *fmt, ...) {
#ifndef NDEBUG
    va_list args;
    va_start(args, fmt);
    daemon_log_v(fmt, args);
    va_end(args);
#else
    (void)fmt;
#endif
}

static AppSettings g_settings;
static HANDLE g_hReloadEvent = NULL;
static HANDLE g_hWaitHandle = NULL;
static HANDLE g_hDaemonMutex = NULL;

void daemon_refresh_update_badge(void) {
    tray_sync_icons(&g_settings);
    settings_ui_refresh_update_badge();
}

static HWND g_hMainWnd = NULL;
static HWINEVENTHOOK g_hHookForeground = NULL;
static HWINEVENTHOOK g_hHookMoveSize = NULL;
static HWINEVENTHOOK g_hHookMinimize = NULL;
static HMODULE g_hWtsApi = NULL;
static bool g_wtsRegistered = false;
static bool g_sessionLocked = false;
static bool g_systemSuspended = false;
static bool g_pendingMonitorRefresh = false;

/* GUID_DEVINTERFACE_MONITOR {E6F07B5F-EE97-4A90-B076-33F57BF4EAA7} */
static const GUID STPP_GUID_DEVINTERFACE_MONITOR = {
    0xe6f07b5f, 0xee97, 0x4a90, { 0xb0, 0x76, 0x33, 0xf5, 0x7b, 0xf4, 0xea, 0xa7 }
};

static HDEVNOTIFY g_hMonitorDevNotify = NULL;
static int g_displayRefreshRetries = 0;
static UINT g_engineTimerMs = 0;
static UINT g_autoTimerMs = 0;
static int g_schedPrevYear = 0;
static int g_schedPrevMonth = 0;
static int g_schedPrevDay = 0;
static int g_schedPrevMin = -1;
static bool g_fxPausedByApp = false;
static int g_solarCachedYmd = 0;
static int g_solarSunriseMin = 420;
static int g_solarSunsetMin = 1080;
static int g_solarCurrentKelvin = 0;
static int g_solarLastBri = -1;
static bool g_transActive = false;
static MAGCOLOREFFECT g_transStartMat;
static MAGCOLOREFFECT g_transTargetMat;
static int g_transStep = 0;
static bool g_cleanedUp = false;

static void schedule_display_refresh(HWND hwnd, UINT delay_ms, bool reset_retries) {
    if (g_cleanedUp || !hwnd || !IsWindow(hwnd)) return;
    if (g_sessionLocked || g_systemSuspended) {
        g_pendingMonitorRefresh = true;
        return;
    }
    if (reset_retries) {
        g_displayRefreshRetries = 0;
    }
    SetTimer(hwnd, IDT_DISPLAY_REFRESH_TIMER, delay_ms, NULL);
}

static int get_local_tz_offset_min(void) {
    TIME_ZONE_INFORMATION tzi;
    DWORD id = GetTimeZoneInformation(&tzi);
    long bias = tzi.Bias;
    if (id == TIME_ZONE_ID_DAYLIGHT) bias += tzi.DaylightBias;
    else if (id == TIME_ZONE_ID_STANDARD) bias += tzi.StandardBias;
    return (int)(-bias);
}

static bool is_foreground_app_paused(void) {
    int count = 0;
    char apps[MAX_PAUSE_APPS][64];
    settings_lock();
    count = g_settings.pause_app_count;
    if (count > MAX_PAUSE_APPS) count = MAX_PAUSE_APPS;
    if (count > 0) memcpy(apps, g_settings.pause_apps, sizeof(apps[0]) * (size_t)count);
    settings_unlock();

    if (count <= 0) return false;

    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    if (!pid || pid == GetCurrentProcessId()) return false;

    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) return false;

    wchar_t path[MAX_PATH];
    DWORD len = MAX_PATH;
    bool paused = false;
    if (QueryFullProcessImageNameW(hProc, 0, path, &len) && len > 0) {
        const wchar_t *base = wcsrchr(path, L'\\');
        base = base ? (base + 1) : path;
        char base_utf8[128];
        wide_to_utf8(base, base_utf8, sizeof(base_utf8));
        for (int i = 0; i < count; i++) {
            if (apps[i][0] && _stricmp(base_utf8, apps[i]) == 0) {
                paused = true;
                break;
            }
        }
    }
    CloseHandle(hProc);
    return paused;
}

static int g_transTotalSteps = TRANS_DEFAULT_STEPS;

static void apply_effective_color_effect(HWND hwnd, bool allow_smooth) {
    if (g_cleanedUp || !hwnd || !IsWindow(hwnd)) return;

    MAGCOLOREFFECT target;
    bool smooth = false;
    int transMs = 400;
    settings_lock();
    mag_compute_effective_matrix(&g_settings, g_fxPausedByApp, g_solarCurrentKelvin, &target);
    smooth = (allow_smooth && g_settings.smooth_transitions);
    transMs = g_settings.smooth_transition_ms;
    settings_unlock();

    MAGCOLOREFFECT cur;
    mag_get_current_matrix(&cur);
    if (mag_matrices_equal(&cur, &target)) {
        if (g_transActive) {
            KillTimer(hwnd, IDT_TRANSITION_TIMER);
            g_transActive = false;
        }
        return;
    }

    if (!smooth) {
        if (g_transActive) {
            KillTimer(hwnd, IDT_TRANSITION_TIMER);
            g_transActive = false;
        }
        if (mag_is_identity_matrix(&target)) {
            mag_restore_default();
        } else if (!mag_apply_matrix(&target)) {
            mag_uninit();
            mag_apply_matrix(&target);
        }
        return;
    }

    g_transStartMat = cur;
    g_transTargetMat = target;
    g_transStep = 0;
    g_transTotalSteps = transMs / TRANS_TIMER_MS;
    if (g_transTotalSteps < 1) g_transTotalSteps = 1;
    g_transActive = true;
    SetTimer(hwnd, IDT_TRANSITION_TIMER, TRANS_TIMER_MS, NULL);
}

static void update_solar_state(HWND hwnd) {
    settings_lock();
    bool on = g_settings.solar_enabled;
    double lat = g_settings.solar_latitude;
    double lon = g_settings.solar_longitude;
    int day_bri = g_settings.solar_day_brightness;
    int night_bri = g_settings.solar_night_brightness;
    int day_k = g_settings.solar_day_kelvin;
    int night_k = g_settings.solar_night_kelvin;
    int trans_min = g_settings.solar_transition_min;
    bool ctrl_bri = g_settings.solar_control_brightness;
    bool ctrl_k = g_settings.solar_control_kelvin;
    settings_unlock();

    if (!on) {
        bool had_k = (g_solarCurrentKelvin != 0);
        g_solarCurrentKelvin = 0;
        g_solarLastBri = -1;
        g_solarCachedYmd = 0;
        if (had_k) apply_effective_color_effect(hwnd, true);
        return;
    }

    SYSTEMTIME st;
    GetLocalTime(&st);
    int ymd = (int)st.wYear * 10000 + (int)st.wMonth * 100 + (int)st.wDay;
    if (ymd != g_solarCachedYmd) {
        int sr = 420, ss = 1080;
        if (solar_calc_sunrise_sunset((int)st.wYear, (int)st.wMonth, (int)st.wDay,
                                      lat, lon, get_local_tz_offset_min(), &sr, &ss)) {
            g_solarSunriseMin = sr;
            g_solarSunsetMin = ss;
        }
        g_solarCachedYmd = ymd;
    }

    int cur_min = (int)st.wHour * 60 + (int)st.wMinute;
    double night = solar_compute_night_factor(cur_min, g_solarSunriseMin, g_solarSunsetMin, trans_min);

    if (ctrl_bri) {
        int target_bri = (int)lround((double)day_bri + (double)(night_bri - day_bri) * night);
        if (target_bri < 0) target_bri = 0;
        if (target_bri > 100) target_bri = 100;
        if (target_bri != g_solarLastBri) {
            g_solarLastBri = target_bri;
            brightness_apply_schedule_target("ALL", target_bri);
        }
    }

    if (ctrl_k) {
        int target_k = (int)lround((double)day_k + (double)(night_k - day_k) * night);
        if (target_k < 1900) target_k = 1900;
        if (target_k > 6500) target_k = 6500;
        if (target_k != g_solarCurrentKelvin) {
            g_solarCurrentKelvin = target_k;
            apply_effective_color_effect(hwnd, true);
        }
    } else if (g_solarCurrentKelvin != 0) {
        g_solarCurrentKelvin = 0;
        apply_effective_color_effect(hwnd, true);
    }
}

static void sync_engine_timer(HWND hwnd) {
    if (g_cleanedUp || !hwnd || !IsWindow(hwnd)) return;

    settings_lock();
    bool auto_enabled = (g_settings.auto_mode == AUTO_MODE_AUTO);
    settings_unlock();

    UINT desired = 0;
    if (auto_enabled && !g_sessionLocked && !g_systemSuspended) {
        desired = taskbar_engine_needs_fast_tick() ? ENGINE_FAST_MS : ENGINE_STEADY_MS;
    }
    if (desired == g_engineTimerMs) return;

    if (desired == 0) {
        KillTimer(hwnd, IDT_ENGINE_TIMER);
    } else {
        SetTimer(hwnd, IDT_ENGINE_TIMER, desired, NULL);
    }
    g_engineTimerMs = desired;
}

static void reset_schedule_cursor(void) {
    g_schedPrevYear = 0;
    g_schedPrevMonth = 0;
    g_schedPrevDay = 0;
    g_schedPrevMin = -1;
}

static int g_solarSchedPrevYmd = 0;
static int g_solarSchedPrevMin = -1;

static void sync_automation_timer(HWND hwnd) {
    if (g_cleanedUp || !hwnd || !IsWindow(hwnd)) return;

    settings_lock();
    bool idle_on = g_settings.idle_dim_enabled;
    int idle_sec = g_settings.idle_dim_timeout_sec;
    bool sched_on = g_settings.schedules_enabled;
    bool solar_on = g_settings.solar_enabled;
    bool solar_sched_on = g_settings.solar_schedules_enabled;
    bool any_sched = false;
    if (sched_on) {
        for (int i = 0; i < g_settings.schedule_count && i < MAX_SCHEDULE_RULES; i++) {
            if (g_settings.schedules[i].enabled) {
                any_sched = true;
                break;
            }
        }
    }
    bool any_solar_sched = false;
    if (solar_sched_on) {
        for (int i = 0; i < g_settings.solar_schedule_count && i < MAX_SOLAR_SCHEDULE_RULES; i++) {
            if (g_settings.solar_schedules[i].enabled) {
                any_solar_sched = true;
                break;
            }
        }
    }
    settings_unlock();

    if (!idle_on && brightness_is_idle_dimmed()) {
        brightness_idle_restore();
    }
    if (!sched_on || !any_sched) {
        reset_schedule_cursor();
    }
    if (!solar_sched_on || !any_solar_sched) {
        g_solarSchedPrevYmd = 0;
        g_solarSchedPrevMin = -1;
    }
    if (!solar_on && (g_solarCurrentKelvin != 0 || g_solarLastBri != -1 || g_solarCachedYmd != 0)) {
        g_solarCurrentKelvin = 0;
        g_solarLastBri = -1;
        g_solarCachedYmd = 0;
        apply_effective_color_effect(hwnd, true);
    }

    UINT desired = 0;
    if (!g_sessionLocked && !g_systemSuspended) {
        if (idle_on) {
            if (brightness_is_idle_dimmed()) {
                desired = 1000;
            } else {
                DWORD half = ((DWORD)(idle_sec > 0 ? idle_sec : 60) * 1000UL) / 2UL;
                if (half < 1000UL) half = 1000UL;
                if (half > 5000UL) half = 5000UL;
                desired = (UINT)half;
            }
        } else if ((sched_on && any_sched) || solar_on || (solar_sched_on && any_solar_sched)) {
            desired = 15000;
        }
    }

    if (desired == g_autoTimerMs) return;

    if (desired == 0) {
        KillTimer(hwnd, IDT_AUTOMATION_TIMER);
    } else {
        SetTimer(hwnd, IDT_AUTOMATION_TIMER, desired, NULL);
    }
    g_autoTimerMs = desired;
}

static void CALLBACK win_event_proc(HWINEVENTHOOK hHook, DWORD event, HWND hwnd,
                                    LONG idObject, LONG idChild,
                                    DWORD dwEventThread, DWORD dwmsEventTime) {
    (void)hHook; (void)hwnd; (void)idObject; (void)idChild;
    (void)dwEventThread; (void)dwmsEventTime;
    taskbar_engine_on_shell_event();
    if (g_hMainWnd) {
        sync_engine_timer(g_hMainWnd);
        if (event == EVENT_SYSTEM_FOREGROUND) {
            settings_lock();
            bool has_pause = (g_settings.pause_app_count > 0);
            settings_unlock();
            if (has_pause) {
                bool paused = is_foreground_app_paused();
                if (paused != g_fxPausedByApp) {
                    g_fxPausedByApp = paused;
                    apply_effective_color_effect(g_hMainWnd, true);
                }
            }
        }
    }
}

static void install_shell_hooks(HWND hwnd) {
    g_hMainWnd = hwnd;
    DWORD flags = WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS;
    g_hHookForeground = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, NULL, win_event_proc, 0, 0, flags);
    g_hHookMoveSize   = SetWinEventHook(EVENT_SYSTEM_MOVESIZEEND, EVENT_SYSTEM_MOVESIZEEND, NULL, win_event_proc, 0, 0, flags);
    g_hHookMinimize   = SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND, NULL, win_event_proc, 0, 0, flags);

    g_hWtsApi = LoadLibraryW(L"wtsapi32.dll");
    if (g_hWtsApi) {
        typedef BOOL (WINAPI *pfnWTSReg)(HWND, DWORD);
        FARPROC p = GetProcAddress(g_hWtsApi, "WTSRegisterSessionNotification");
        pfnWTSReg fnReg = NULL;
        memcpy(&fnReg, &p, sizeof(fnReg));
        if (fnReg && fnReg(hwnd, NOTIFY_FOR_THIS_SESSION)) {
            g_wtsRegistered = true;
        }
    }

    DEV_BROADCAST_DEVICEINTERFACE_W dbi;
    memset(&dbi, 0, sizeof(dbi));
    dbi.dbcc_size = sizeof(dbi);
    dbi.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
    dbi.dbcc_classguid = STPP_GUID_DEVINTERFACE_MONITOR;
    g_hMonitorDevNotify = RegisterDeviceNotificationW(hwnd, &dbi, DEVICE_NOTIFY_WINDOW_HANDLE);
}

static void uninstall_shell_hooks(HWND hwnd) {
    if (g_hMonitorDevNotify) {
        UnregisterDeviceNotification(g_hMonitorDevNotify);
        g_hMonitorDevNotify = NULL;
    }
    if (g_hHookForeground) { UnhookWinEvent(g_hHookForeground); g_hHookForeground = NULL; }
    if (g_hHookMoveSize)   { UnhookWinEvent(g_hHookMoveSize);   g_hHookMoveSize = NULL; }
    if (g_hHookMinimize)   { UnhookWinEvent(g_hHookMinimize);   g_hHookMinimize = NULL; }

    if (g_hWtsApi) {
        if (g_wtsRegistered && hwnd) {
            typedef BOOL (WINAPI *pfnWTSUnreg)(HWND);
            FARPROC p = GetProcAddress(g_hWtsApi, "WTSUnRegisterSessionNotification");
            pfnWTSUnreg fnUnreg = NULL;
            memcpy(&fnUnreg, &p, sizeof(fnUnreg));
            if (fnUnreg) fnUnreg(hwnd);
            g_wtsRegistered = false;
        }
        FreeLibrary(g_hWtsApi);
        g_hWtsApi = NULL;
    }
    g_hMainWnd = NULL;
}

static VOID CALLBACK settings_reload_callback(PVOID lpParam, BOOLEAN TimerOrWaitFired) {
    (void)TimerOrWaitFired;
    HWND hwnd = (HWND)lpParam;
    if (hwnd && IsWindow(hwnd)) {
        PostMessageW(hwnd, WM_APP_RELOAD_SETTINGS, 0, 0);
    }
}

static void cleanup_all(HWND hwnd) {
    if (g_cleanedUp) return;
    g_cleanedUp = true;
    KillTimer(hwnd, IDT_ENGINE_TIMER);
    KillTimer(hwnd, IDT_UPDATE_STARTUP_TIMER);
    KillTimer(hwnd, IDT_UPDATE_PERIODIC_TIMER);
    KillTimer(hwnd, IDT_UPDATE_PENDING_TIMER);
    KillTimer(hwnd, IDT_AUTOMATION_TIMER);
    KillTimer(hwnd, IDT_TRANSITION_TIMER);
    KillTimer(hwnd, IDT_DISPLAY_REFRESH_TIMER);
    g_engineTimerMs = 0;
    g_autoTimerMs = 0;
    g_transActive = false;

    uninstall_shell_hooks(hwnd);

    if (g_hWaitHandle) {
        UnregisterWaitEx(g_hWaitHandle, INVALID_HANDLE_VALUE);
        g_hWaitHandle = NULL;
    }
    if (g_hReloadEvent) {
        CloseHandle(g_hReloadEvent);
        g_hReloadEvent = NULL;
    }

    settings_ui_cleanup();
    updater_cleanup();
    MSG pendMsg;
    while (PeekMessageW(&pendMsg, NULL, WM_APP_UPDATE_RESULT, WM_APP_UPDATE_RESULT, PM_REMOVE)) {
        free((void *)pendMsg.lParam);
    }
    while (PeekMessageW(&pendMsg, NULL, WM_APP_UPDATE_INSTALL_DONE, WM_APP_UPDATE_INSTALL_DONE, PM_REMOVE)) {
        UpdateInstallResult *inst = (UpdateInstallResult *)pendMsg.lParam;
        if (inst) {
            if (inst->temp_path[0]) DeleteFileW(inst->temp_path);
            free(inst);
        }
    }
    while (PeekMessageW(&pendMsg, NULL, WM_APP_EXT_BRIGHTNESS_CHANGED, WM_APP_EXT_BRIGHTNESS_CHANGED, PM_REMOVE)) {
        free((void *)pendMsg.lParam);
    }
    hotkeys_cleanup();
    flyout_cleanup();
    brightness_cleanup();
    taskbar_engine_stop(&g_settings);
    mag_uninit();
    tray_cleanup();
}

static AppSettings g_tickSnap; /* Only scalar engine fields are copied */

static void run_engine_tick_locked(void) {
    settings_lock();
    g_tickSnap.auto_mode = g_settings.auto_mode;
    g_tickSnap.hide_taskbar_when_fullscreen = g_settings.hide_taskbar_when_fullscreen;
    g_tickSnap.disable_large_screen_override = g_settings.disable_large_screen_override;
    g_tickSnap.large_screen_threshold = g_settings.large_screen_threshold;
    g_tickSnap.detection_mode = g_settings.detection_mode;
    settings_unlock();

    taskbar_engine_tick(&g_tickSnap);
}

static void sync_update_timer(HWND hwnd, bool allow_immediate) {
    if (g_cleanedUp || !hwnd || !IsWindow(hwnd)) return;

    const ULONGLONG MAX_TIMER_MS = 24ULL * 86400ULL * 1000ULL; /* Under USER_TIMER_MAXIMUM (~24.85 days) */
    const UINT RETRY_BACKOFF_MS = 600000U; /* 10 min retry if check failed / overdue */

    if (g_sessionLocked || g_systemSuspended || updater_is_checking()) {
        KillTimer(hwnd, IDT_UPDATE_PERIODIC_TIMER);
        return;
    }

    settings_lock();
    g_tickSnap.check_for_updates = g_settings.check_for_updates;
    g_tickSnap.update_frequency = g_settings.update_frequency;
    settings_copy_str(g_tickSnap.last_update_check, sizeof(g_tickSnap.last_update_check),
                      g_settings.last_update_check);
    settings_unlock();

    ULONGLONG wait_ms = 0;
    if (!updater_ms_until_next_check(&g_tickSnap, &wait_ms)) {
        KillTimer(hwnd, IDT_UPDATE_PERIODIC_TIMER);
        return;
    }

    if (wait_ms == 0) {
        KillTimer(hwnd, IDT_UPDATE_PERIODIC_TIMER);
        if (allow_immediate) {
            updater_check_async(hwnd, false, &g_settings);
        } else {
            SetTimer(hwnd, IDT_UPDATE_PERIODIC_TIMER, RETRY_BACKOFF_MS, NULL);
        }
        return;
    }

    if (wait_ms > MAX_TIMER_MS) wait_ms = MAX_TIMER_MS;
    SetTimer(hwnd, IDT_UPDATE_PERIODIC_TIMER, (UINT)wait_ms, NULL);
}

static void reapply_color_effect_if_enabled(void) {
    if (g_hMainWnd) {
        apply_effective_color_effect(g_hMainWnd, false);
        return;
    }
    MAGCOLOREFFECT eff;
    settings_lock();
    mag_compute_effective_matrix(&g_settings, g_fxPausedByApp, g_solarCurrentKelvin, &eff);
    settings_unlock();

    if (!mag_is_identity_matrix(&eff)) {
        if (!mag_apply_matrix(&eff)) {
            mag_uninit();
            mag_apply_matrix(&eff);
        }
    }
}

static void run_automation_tick(HWND hwnd) {
    settings_lock();
    g_tickSnap.idle_dim_enabled = g_settings.idle_dim_enabled;
    g_tickSnap.idle_dim_timeout_sec = g_settings.idle_dim_timeout_sec;
    g_tickSnap.idle_dim_level = g_settings.idle_dim_level;
    g_tickSnap.schedules_enabled = g_settings.schedules_enabled;
    g_tickSnap.schedule_count = g_settings.schedule_count;
    if (g_tickSnap.schedules_enabled && g_tickSnap.schedule_count > 0) {
        int sc = g_tickSnap.schedule_count;
        if (sc > MAX_SCHEDULE_RULES) sc = MAX_SCHEDULE_RULES;
        memcpy(g_tickSnap.schedules, g_settings.schedules, sizeof(BrightnessScheduleRule) * (size_t)sc);
    }
    g_tickSnap.solar_schedules_enabled = g_settings.solar_schedules_enabled;
    g_tickSnap.solar_schedule_count = g_settings.solar_schedule_count;
    if (g_tickSnap.solar_schedules_enabled && g_tickSnap.solar_schedule_count > 0) {
        int ssc = g_tickSnap.solar_schedule_count;
        if (ssc > MAX_SOLAR_SCHEDULE_RULES) ssc = MAX_SOLAR_SCHEDULE_RULES;
        memcpy(g_tickSnap.solar_schedules, g_settings.solar_schedules, sizeof(SolarScheduleRule) * (size_t)ssc);
    }
    settings_unlock();

    if (g_tickSnap.schedules_enabled && g_tickSnap.schedule_count > 0) {
        SYSTEMTIME st;
        GetLocalTime(&st);
        int cur_min = (int)st.wHour * 60 + (int)st.wMinute;
        if (g_schedPrevYear == 0) {
            g_schedPrevYear = (int)st.wYear;
            g_schedPrevMonth = (int)st.wMonth;
            g_schedPrevDay = (int)st.wDay;
            g_schedPrevMin = cur_min - 1;
        }
        int matched[MAX_SCHEDULE_RULES];
        int mcount = brightness_collect_matching_schedules(
            &g_tickSnap,
            g_schedPrevYear, g_schedPrevMonth, g_schedPrevDay, g_schedPrevMin,
            (int)st.wYear, (int)st.wMonth, (int)st.wDay, cur_min,
            matched, MAX_SCHEDULE_RULES
        );
        g_schedPrevYear = (int)st.wYear;
        g_schedPrevMonth = (int)st.wMonth;
        g_schedPrevDay = (int)st.wDay;
        g_schedPrevMin = cur_min;

        for (int k = 0; k < mcount; k++) {
            const BrightnessScheduleRule *sr = &g_tickSnap.schedules[matched[k]];
            brightness_apply_schedule_target(sr->target_monitor_id, sr->brightness);

            if (sr->effect_action != SCHED_EFFECT_NONE) {
                bool apply_fx = false;
                bool disable_fx = false;
                settings_lock();
                if (sr->effect_action == SCHED_EFFECT_OFF) {
                    if (g_settings.is_negative_enabled) {
                        g_settings.is_negative_enabled = false;
                        disable_fx = true;
                    }
                } else if (sr->effect_action == SCHED_EFFECT_SET && sr->effect_name[0]) {
                    settings_copy_str(g_settings.active_color_effect, sizeof(g_settings.active_color_effect), sr->effect_name);
                    g_settings.is_negative_enabled = true;
                    apply_fx = true;
                }
                settings_unlock();

                if (apply_fx || disable_fx) {
                    apply_effective_color_effect(hwnd, true);
                    settings_save_locked(&g_settings);
                    settings_ui_refresh();
                }
            }
        }
    }

    update_solar_state(hwnd);

    if (g_tickSnap.solar_schedules_enabled && g_tickSnap.solar_schedule_count > 0) {
        SYSTEMTIME st;
        GetLocalTime(&st);
        int cur_ymd = (int)st.wYear * 10000 + (int)st.wMonth * 100 + (int)st.wDay;
        int cur_min = (int)st.wHour * 60 + (int)st.wMinute;
        if (g_solarSchedPrevYmd == 0) {
            g_solarSchedPrevYmd = cur_ymd;
            g_solarSchedPrevMin = cur_min - 1;
        }
        bool applied_solar_sched = false;
        int sc = g_tickSnap.solar_schedule_count;
        if (sc > MAX_SOLAR_SCHEDULE_RULES) sc = MAX_SOLAR_SCHEDULE_RULES;
        for (int k = 0; k < sc; k++) {
            const SolarScheduleRule *sr = &g_tickSnap.solar_schedules[k];
            if (!sr->enabled) continue;
            int rmin = sr->hour * 60 + sr->minute;
            bool match = false;
            if (cur_ymd == g_solarSchedPrevYmd) {
                match = (rmin > g_solarSchedPrevMin && rmin <= cur_min);
            } else {
                match = (rmin > g_solarSchedPrevMin || rmin <= cur_min);
            }
            if (match) {
                settings_lock();
                g_settings.color_temp_enabled = true;
                g_settings.color_temp_kelvin = sr->kelvin;
                settings_unlock();
                applied_solar_sched = true;
            }
        }
        g_solarSchedPrevYmd = cur_ymd;
        g_solarSchedPrevMin = cur_min;
        if (applied_solar_sched) {
            apply_effective_color_effect(hwnd, true);
            settings_save_locked(&g_settings);
            settings_ui_refresh();
        }
    }

    if (g_tickSnap.idle_dim_enabled) {
        LASTINPUTINFO lii;
        lii.cbSize = sizeof(lii);
        if (GetLastInputInfo(&lii)) {
            DWORD idle_ms = GetTickCount() - lii.dwTime;
            DWORD thresh_ms = (DWORD)(g_tickSnap.idle_dim_timeout_sec > 0 ? g_tickSnap.idle_dim_timeout_sec : 300) * 1000UL;
            if (idle_ms >= thresh_ms) {
                if (!brightness_is_idle_dimmed()) {
                    brightness_idle_dim(g_tickSnap.idle_dim_level);
                }
            } else {
                if (brightness_is_idle_dimmed()) {
                    brightness_idle_restore();
                }
            }
        }
    }

    sync_automation_timer(hwnd);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam) {
    UINT restartMsg = tray_get_taskbar_restart_msg();
    if (restartMsg != 0 && uMsg == restartMsg) {
        if (g_cleanedUp) return 0;
        tray_on_message(hwnd, uMsg, wParam, lParam, &g_settings);
        taskbar_engine_invalidate_cache();
        sync_engine_timer(hwnd);
        return 0;
    }

    switch (uMsg) {
        case WM_CREATE:
            SetTimer(hwnd, IDT_UPDATE_STARTUP_TIMER, 5000, NULL);
            return 0;

        case WM_TIMER:
            if (g_cleanedUp) return 0;
            if (wParam == IDT_ENGINE_TIMER) {
                run_engine_tick_locked();
                sync_engine_timer(hwnd);
            } else if (wParam == IDT_UPDATE_STARTUP_TIMER) {
                KillTimer(hwnd, IDT_UPDATE_STARTUP_TIMER);
                sync_update_timer(hwnd, true);
            } else if (wParam == IDT_UPDATE_PERIODIC_TIMER) {
                KillTimer(hwnd, IDT_UPDATE_PERIODIC_TIMER);
                sync_update_timer(hwnd, true);
            } else if (wParam == IDT_UPDATE_PENDING_TIMER) {
                updater_flush_pending(hwnd, settings_ui_get_hwnd(), &g_settings);
                if (!updater_has_unnotified_pending()) {
                    KillTimer(hwnd, IDT_UPDATE_PENDING_TIMER);
                }
            } else if (wParam == IDT_AUTOMATION_TIMER) {
                run_automation_tick(hwnd);
            } else if (wParam == IDT_DISPLAY_REFRESH_TIMER) {
                KillTimer(hwnd, IDT_DISPLAY_REFRESH_TIMER);
                if (g_sessionLocked || g_systemSuspended) {
                    g_pendingMonitorRefresh = true;
                } else {
                    taskbar_engine_invalidate_cache();
                    brightness_refresh_monitors();
                    hotkeys_reload();
                    settings_ui_refresh();
                    reapply_color_effect_if_enabled();
                    sync_engine_timer(hwnd);
                    tray_sync_icons(&g_settings);

                    /* Retry with backoff if an external display is still finishing DP/USB-C training */
                    if (brightness_needs_retry() && g_displayRefreshRetries < 2) {
                        UINT backoff = (g_displayRefreshRetries == 0) ? 2500 : 4500;
                        g_displayRefreshRetries++;
                        daemon_log("WndProc: scheduling DDC retry #%d in %ums", g_displayRefreshRetries, backoff);
                        SetTimer(hwnd, IDT_DISPLAY_REFRESH_TIMER, backoff, NULL);
                    } else {
                        g_displayRefreshRetries = 0;
                    }
                }
            } else if (wParam == IDT_TRANSITION_TIMER) {
                if (!g_transActive) {
                    KillTimer(hwnd, IDT_TRANSITION_TIMER);
                } else {
                    g_transStep++;
                    if (g_transStep >= g_transTotalSteps) {
                        KillTimer(hwnd, IDT_TRANSITION_TIMER);
                        g_transActive = false;
                        if (mag_is_identity_matrix(&g_transTargetMat)) {
                            mag_restore_default();
                        } else {
                            mag_apply_matrix(&g_transTargetMat);
                        }
                    } else {
                        float t = (float)g_transStep / (float)g_transTotalSteps;
                        t = t * t * (3.0f - 2.0f * t);
                        MAGCOLOREFFECT step;
                        mag_lerp_matrix(&g_transStartMat, &g_transTargetMat, t, &step);
                        mag_apply_matrix(&step);
                    }
                }
            }
            return 0;

        case WM_APP_APPLY_COLOR_EFFECT:
            if (g_cleanedUp) return 0;
            g_fxPausedByApp = is_foreground_app_paused();
            if (wParam != 0) {
                /* Force solar recompute when solar settings changed */
                g_solarCachedYmd = 0;
                g_solarLastBri = -1;
                update_solar_state(hwnd);
            }
            apply_effective_color_effect(hwnd, lParam != 0);
            sync_automation_timer(hwnd);
            tray_sync_icons(&g_settings);
            return 0;

        case WM_APP_SYNC_TIMER:
            if (g_cleanedUp) return 0;
            taskbar_engine_on_shell_event();
            sync_engine_timer(hwnd);
            sync_automation_timer(hwnd);
            sync_update_timer(hwnd, false);
            tray_sync_icons(&g_settings);
            return 0;

        case WM_WTSSESSION_CHANGE:
            if (g_cleanedUp) return 0;
            if (wParam == WTS_SESSION_LOCK) {
                g_sessionLocked = true;
                KillTimer(hwnd, IDT_DISPLAY_REFRESH_TIMER);
                sync_engine_timer(hwnd);
                sync_automation_timer(hwnd);
                sync_update_timer(hwnd, false);
            } else if (wParam == WTS_SESSION_UNLOCK) {
                g_sessionLocked = false;
                taskbar_engine_invalidate_cache();
                reapply_color_effect_if_enabled();
                if (g_pendingMonitorRefresh) {
                    g_pendingMonitorRefresh = false;
                    brightness_refresh_monitors();
                    hotkeys_reload();
                    settings_ui_refresh();
                    tray_sync_icons(&g_settings);
                }
                /* Displays waking from DPMS on unlock often need ~1.5-2s before DDC/CI replies */
                schedule_display_refresh(hwnd, 1800, true);

                if (brightness_is_idle_dimmed()) {
                    brightness_idle_restore();
                }
                reset_schedule_cursor();
                sync_engine_timer(hwnd);
                sync_automation_timer(hwnd);
                sync_update_timer(hwnd, true);
                if (updater_has_unnotified_pending()) {
                    updater_flush_pending(hwnd, settings_ui_get_hwnd(), &g_settings);
                    if (!updater_has_unnotified_pending()) KillTimer(hwnd, IDT_UPDATE_PENDING_TIMER);
                }
            }
            return 0;

        case WM_POWERBROADCAST:
            if (g_cleanedUp) return TRUE;
            if (wParam == PBT_APMSUSPEND) {
                g_systemSuspended = true;
                g_pendingMonitorRefresh = true;
                KillTimer(hwnd, IDT_DISPLAY_REFRESH_TIMER);
                sync_engine_timer(hwnd);
                sync_automation_timer(hwnd);
                sync_update_timer(hwnd, false);
            } else if (wParam == PBT_APMRESUMEAUTOMATIC || wParam == PBT_APMRESUMESUSPEND) {
                bool needRefresh = (g_systemSuspended || g_pendingMonitorRefresh);
                g_systemSuspended = false;
                taskbar_engine_invalidate_cache();
                if (g_sessionLocked) {
                    g_pendingMonitorRefresh = true;
                } else {
                    if (needRefresh) {
                        g_pendingMonitorRefresh = false;
                        brightness_refresh_monitors();
                        hotkeys_reload();
                        settings_ui_refresh();
                        tray_sync_icons(&g_settings);
                    }
                    /* Always follow up after resume once DP/HDMI/USB-C monitors wake */
                    schedule_display_refresh(hwnd, 2500, true);

                    if (brightness_is_idle_dimmed()) {
                        brightness_idle_restore();
                    }
                    reapply_color_effect_if_enabled();
                }
                reset_schedule_cursor();
                sync_engine_timer(hwnd);
                sync_automation_timer(hwnd);
                sync_update_timer(hwnd, true);
            }
            return TRUE;

        case WM_APP_TRAYMSG:
            if (g_cleanedUp) return 0;
            tray_on_message(hwnd, uMsg, wParam, lParam, &g_settings);
            return 0;

        case WM_HOTKEY:
            if (g_cleanedUp) return 0;
            daemon_log("WndProc: WM_HOTKEY id=0x%Ix lParam=0x%Ix", (size_t)wParam, (size_t)lParam);
            hotkeys_handle_message(wParam, lParam);
            return 0;

        case WM_APP_SHOW_SETTINGS:
            if (g_cleanedUp) return 0;
            daemon_log("WndProc: WM_APP_SHOW_SETTINGS");
            settings_ui_show(hwnd);
            return 0;

        case WM_APP_SHOW_SETTINGS_TAB:
            if (g_cleanedUp) return 0;
            daemon_log("WndProc: WM_APP_SHOW_SETTINGS_TAB tab=%d", (int)wParam);
            settings_ui_show_tab(hwnd, (int)wParam);
            return 0;

        case WM_APP_SHOW_FLYOUT:
            if (g_cleanedUp) return 0;
            daemon_log("WndProc: WM_APP_SHOW_FLYOUT");
            flyout_toggle(hwnd, tray_get_primary_uid());
            return 0;

        case WM_APP_UPDATE_RESULT:
            if (g_cleanedUp) {
                free((void *)lParam);
                return 0;
            }
            updater_handle_result(hwnd, settings_ui_get_hwnd(), &g_settings, (UpdateCheckResult *)lParam);
            if (updater_has_unnotified_pending()) {
                SetTimer(hwnd, IDT_UPDATE_PENDING_TIMER, 60000, NULL);
            } else {
                KillTimer(hwnd, IDT_UPDATE_PENDING_TIMER);
            }
            sync_update_timer(hwnd, false);
            return 0;

        case WM_APP_UPDATE_BALLOON_CLICK:
            if (g_cleanedUp) return 0;
            updater_on_balloon_click(hwnd, settings_ui_get_hwnd(), &g_settings);
            if (!updater_has_unnotified_pending()) {
                KillTimer(hwnd, IDT_UPDATE_PENDING_TIMER);
            }
            return 0;

        case WM_APP_UPDATE_INSTALL_DONE:
            if (g_cleanedUp) {
                free((void *)lParam);
                return 0;
            }
            updater_handle_install_result(hwnd, settings_ui_get_hwnd(), (UpdateInstallResult *)lParam);
            return 0;

        case WM_APP_EXT_BRIGHTNESS_CHANGED: {
            char *hw_id = (char *)lParam;
            int bri = (int)wParam;
            if (!g_cleanedUp && hw_id) {
                flyout_update_values();
                settings_ui_on_brightness_changed(hw_id, bri);
                tray_sync_icons(&g_settings);
            }
            free(hw_id);
            return 0;
        }

        case WM_APP_RELOAD_SETTINGS: {
            if (g_cleanedUp) return 0;
            AppSettings *loaded = (AppSettings *)malloc(sizeof(AppSettings));
            if (!loaded) return 0;

            bool ok = settings_load(loaded);
            if (!ok) {
                free(loaded);
                return 0;
            }

            MAGCOLOREFFECT eff;
            settings_lock();
            AutoModeType prevMode = g_settings.auto_mode;
            bool prevStartup = g_settings.start_on_login;
            g_settings = *loaded;
            bool negEnabled = g_settings.is_negative_enabled;
            AutoModeType mode = g_settings.auto_mode;
            bool newStartup = g_settings.start_on_login;
            if (negEnabled) {
                mag_get_matrix_for_settings(g_settings.active_color_effect, &g_settings, &eff);
            }
            settings_unlock();
            free(loaded);

            if (newStartup != prevStartup) {
                startup_set(newStartup);
            }
            g_solarCachedYmd = 0;
            g_solarLastBri = -1;
            g_fxPausedByApp = is_foreground_app_paused();
            apply_effective_color_effect(hwnd, false);

            if (prevMode != AUTO_MODE_NONE && mode == AUTO_MODE_NONE) {
                taskbar_engine_restore(true);
            }
            flyout_hide();
            taskbar_engine_invalidate_cache();
            brightness_refresh_monitors();
            hotkeys_reload();
            settings_ui_refresh();
            reset_schedule_cursor();
            sync_engine_timer(hwnd);
            sync_automation_timer(hwnd);
            sync_update_timer(hwnd, false);
            return 0;
        }

        case WM_SETTINGCHANGE:
            if (g_cleanedUp) return 0;
            if (wParam == 0 && (!lParam || _wcsicmp((const wchar_t *)lParam, L"ImmersiveColorSet") == 0)) {
                tray_sync_icons(&g_settings);
            }
            if (wParam == SPI_SETWORKAREA ||
                (wParam == 0 && lParam && _wcsicmp((const wchar_t *)lParam, L"TraySettings") == 0)) {
                taskbar_engine_invalidate_cache();
                sync_engine_timer(hwnd);
            }
            return 0;

        case WM_TIMECHANGE:
            if (g_cleanedUp) return 0;
            sync_update_timer(hwnd, true);
            return 0;

        case WM_DISPLAYCHANGE:
            if (g_cleanedUp) return 0;
            flyout_hide();
            taskbar_engine_invalidate_cache();
            if (g_sessionLocked || g_systemSuspended) {
                g_pendingMonitorRefresh = true;
            } else {
                reapply_color_effect_if_enabled();
                /* Debounce so Windows finishes updating display topology, EDID, and WMI */
                schedule_display_refresh(hwnd, 600, true);
            }
            sync_engine_timer(hwnd);
            return 0;

        case WM_DEVICECHANGE:
            if (g_cleanedUp) return TRUE;
            if (wParam == DBT_DEVICEARRIVAL || wParam == DBT_DEVICEREMOVECOMPLETE) {
                bool is_monitor_evt = false;
                if (lParam != 0) {
                    const DEV_BROADCAST_HDR *hdr = (const DEV_BROADCAST_HDR *)lParam;
                    if (hdr->dbch_devicetype == DBT_DEVTYP_DEVICEINTERFACE) {
                        const DEV_BROADCAST_DEVICEINTERFACE_W *di = (const DEV_BROADCAST_DEVICEINTERFACE_W *)lParam;
                        is_monitor_evt = (memcmp(&di->dbcc_classguid, &STPP_GUID_DEVINTERFACE_MONITOR, sizeof(GUID)) == 0);
                    }
                } else {
                    is_monitor_evt = true;
                }
                if (is_monitor_evt) {
                    schedule_display_refresh(hwnd, 1500, true);
                }
            } else if (wParam == DBT_DEVNODES_CHANGED && !g_hMonitorDevNotify) {
                /* Only fall back to generic device-tree broadcasts if interface registration failed */
                schedule_display_refresh(hwnd, 1500, true);
            }
            return TRUE;

        case WM_QUERYENDSESSION:
            return TRUE;

        case WM_ENDSESSION:
            if (wParam) {
                cleanup_all(hwnd);
            }
            return 0;

        case WM_CLOSE:
            daemon_log("WndProc: WM_CLOSE received, destroying window");
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            daemon_log("WndProc: WM_DESTROY received");
            cleanup_all(hwnd);
            daemon_log("WndProc: PostQuitMessage(0)");
            PostQuitMessage(0);
            return 0;
    }

    return DefWindowProcW(hwnd, uMsg, wParam, lParam);
}

static void crash_append_str(char *dst, size_t cap, size_t *pos, const char *s) {
    while (*s && *pos + 1 < cap) {
        dst[(*pos)++] = *s++;
    }
}

static void crash_append_hex(char *dst, size_t cap, size_t *pos, ULONG_PTR val, int nibbles) {
    static const char hex[] = "0123456789ABCDEF";
    for (int i = nibbles - 1; i >= 0 && *pos + 1 < cap; i--) {
        dst[(*pos)++] = hex[(val >> (i * 4)) & 0xFU];
    }
}

static LONG WINAPI unhandled_exception_handler(EXCEPTION_POINTERS *pExceptionInfo) {
    /* Avoid acquiring g_logCs or CRT stdio/heap on crash */
    if (g_logPath[0] && pExceptionInfo && pExceptionInfo->ExceptionRecord) {
        HANDLE hFile = CreateFileW(g_logPath, FILE_APPEND_DATA,
                                   FILE_SHARE_READ | FILE_SHARE_WRITE,
                                   NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hFile != INVALID_HANDLE_VALUE) {
            char line[160];
            size_t pos = 0;
            crash_append_str(line, sizeof(line), &pos, "CRASH: Unhandled Exception Code 0x");
            crash_append_hex(line, sizeof(line), &pos, pExceptionInfo->ExceptionRecord->ExceptionCode, 8);
            crash_append_str(line, sizeof(line), &pos, " at 0x");
            crash_append_hex(line, sizeof(line), &pos,
                             (ULONG_PTR)pExceptionInfo->ExceptionRecord->ExceptionAddress,
                             (int)(sizeof(void *) * 2));
            crash_append_str(line, sizeof(line), &pos, "\r\n");
            DWORD written = 0;
            WriteFile(hFile, line, (DWORD)pos, &written, NULL);
            CloseHandle(hFile);
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

static bool cmdline_has_flag(LPCWSTR cmdLine, LPCWSTR flag) {
    if (!cmdLine || !flag || !*flag) return false;
    size_t flen = wcslen(flag);
    const wchar_t *p = cmdLine;
    while (*p) {
        while (*p == L' ' || *p == L'\t') p++;
        if (!*p) break;
        const wchar_t *start = p;
        if (*p == L'\"') {
            p++;
            start = p;
            while (*p && *p != L'\"') p++;
            size_t tlen = (size_t)(p - start);
            if (tlen == flen && _wcsnicmp(start, flag, flen) == 0) return true;
            if (*p == L'\"') p++;
        } else {
            while (*p && *p != L' ' && *p != L'\t') p++;
            size_t tlen = (size_t)(p - start);
            if (tlen == flen && _wcsnicmp(start, flag, flen) == 0) return true;
        }
    }
    return false;
}

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPWSTR lpCmdLine, int nShowCmd) {
    (void)hPrevInstance; (void)nShowCmd;

    InitOnceExecuteOnce(&g_logCsOnce, init_log_cs, NULL, NULL);
    SetUnhandledExceptionFilter(unhandled_exception_handler);
    HRESULT hrCom = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    bool need_co_uninit = (hrCom == S_OK || hrCom == S_FALSE);

    daemon_log("wWinMain: starting SmartTaskbar++ v%s", APP_VERSION_A);

    bool is_silent = (cmdline_has_flag(lpCmdLine, L"--startup") ||
                      cmdline_has_flag(lpCmdLine, L"--silent") ||
                      cmdline_has_flag(lpCmdLine, L"--background"));
    bool after_update = cmdline_has_flag(lpCmdLine, L"--after-update");

    /* 1. Single Instance Check (wait briefly after an in-place update for the old process to exit) */
    g_hDaemonMutex = CreateMutexW(NULL, TRUE, DAEMON_MUTEX_NAME);
    if (after_update && g_hDaemonMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        daemon_log("wWinMain: --after-update waiting for previous instance to release mutex");
        for (int attempt = 0; attempt < 50; attempt++) {
            CloseHandle(g_hDaemonMutex);
            Sleep(200);
            g_hDaemonMutex = CreateMutexW(NULL, TRUE, DAEMON_MUTEX_NAME);
            if (!g_hDaemonMutex || GetLastError() != ERROR_ALREADY_EXISTS) {
                break;
            }
        }
    }
    if (!g_hDaemonMutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        daemon_log("wWinMain: another instance already exists (error %lu)", GetLastError());
        if (g_hDaemonMutex) CloseHandle(g_hDaemonMutex);

        if (!is_silent) {
            HWND hExisting = FindWindowW(L"SmartTaskbar_Daemon_Class", L"SmartTaskbar Daemon");
            daemon_log("wWinMain: signaling existing daemon %p to open settings", (void *)hExisting);
            if (hExisting) {
                AllowSetForegroundWindow(ASFW_ANY);
                PostMessageW(hExisting, WM_APP_SHOW_SETTINGS, 0, 0);
            }
        }
        if (need_co_uninit) CoUninitialize();
        return 0;
    }
    daemon_log("wWinMain: acquired daemon mutex");

    /* Remove any leftover previous binary / stale temp update installers from prior updates */
    updater_cleanup_leftovers();

    /* 2. High DPI Awareness */
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    /* 3. Register Hidden Daemon Window Class */
    const wchar_t CLASS_NAME[] = L"SmartTaskbar_Daemon_Class";
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(WNDCLASSEXW));
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = CLASS_NAME;
    RegisterClassExW(&wc);

    HWND hwnd = CreateWindowExW(
        0, CLASS_NAME, L"SmartTaskbar Daemon", WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
        NULL, NULL, hInstance, NULL
    );

    if (!hwnd) {
        daemon_log("wWinMain: CreateWindowExW failed (error %lu)", GetLastError());
        ReleaseMutex(g_hDaemonMutex);
        CloseHandle(g_hDaemonMutex);
        if (need_co_uninit) CoUninitialize();
        return 1;
    }
    daemon_log("wWinMain: window created successfully: %p", (void *)hwnd);

    /* Allow a non-elevated second launch to signal an elevated daemon to show Settings */
    HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
    if (hUser32) {
        typedef BOOL (WINAPI *pfnChangeWindowMessageFilterEx)(HWND, UINT, DWORD, PVOID);
        FARPROC p = GetProcAddress(hUser32, "ChangeWindowMessageFilterEx");
        pfnChangeWindowMessageFilterEx fnFilter = NULL;
        memcpy(&fnFilter, &p, sizeof(fnFilter));
        if (fnFilter) fnFilter(hwnd, WM_APP_SHOW_SETTINGS, 1 /* MSGFLT_ALLOW */, NULL);
    }

    /* 4. Load Settings & Apply Color Effect */
    MAGCOLOREFFECT initEff;
    settings_lock();
    settings_load(&g_settings);
    bool initNeg = g_settings.is_negative_enabled;
    if (initNeg) {
        mag_get_matrix_for_settings(g_settings.active_color_effect, &g_settings, &initEff);
    }
    settings_unlock();

    if (initNeg) {
        mag_apply_matrix(&initEff);
    }

    /* 5. Initialize Subsystems */
    taskbar_engine_init(hwnd);
    tray_init(hwnd, hInstance);
    brightness_init(hwnd, &g_settings);
    flyout_init(hInstance, hwnd, &g_settings);
    settings_ui_init(hInstance, hwnd, &g_settings);
    hotkeys_init(hwnd, &g_settings);
    install_shell_hooks(hwnd);
    g_fxPausedByApp = is_foreground_app_paused();
    sync_engine_timer(hwnd);
    sync_automation_timer(hwnd);
    if (g_settings.solar_enabled) update_solar_state(hwnd);
    apply_effective_color_effect(hwnd, false);
    tray_sync_icons(&g_settings);

    /* Open Settings on cold start unless launched silently, or reopen after an update if it was open */
    int reopen_tab = after_update ? updater_consume_reopen_settings_tab() : -1;
    if (reopen_tab >= 0) {
        settings_ui_show_tab(hwnd, reopen_tab);
    } else if (!is_silent || cmdline_has_flag(lpCmdLine, L"--settings")) {
        settings_ui_show(hwnd);
    }

    /* 6. Register Named Event Listener for External Settings Reload */
    g_hReloadEvent = CreateEventW(NULL, FALSE, FALSE, SETTINGS_RELOAD_EVENT_NAME);
    if (g_hReloadEvent) {
        RegisterWaitForSingleObject(&g_hWaitHandle, g_hReloadEvent, settings_reload_callback, hwnd, INFINITE, WT_EXECUTEDEFAULT);
    }

    /* 7. Message Loop */
    daemon_log("wWinMain: entering message loop");
    MSG msg;
    BOOL bRet;
    while ((bRet = GetMessageW(&msg, NULL, 0, 0)) != 0) {
        if (bRet == -1) {
            daemon_log("wWinMain: GetMessageW error %lu", GetLastError());
            break;
        }
        if (settings_ui_is_dialog_message(&msg)) {
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    daemon_log("wWinMain: message loop exited with code %d", (int)msg.wParam);
    cleanup_all(hwnd);

    /* 8. Release Mutex & COM */
    if (g_hDaemonMutex) {
        ReleaseMutex(g_hDaemonMutex);
        CloseHandle(g_hDaemonMutex);
        g_hDaemonMutex = NULL;
    }
    if (need_co_uninit) CoUninitialize();

    return (int)msg.wParam;
}

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPSTR lpCmdLine, int nShowCmd) {
    (void)lpCmdLine;
    static wchar_t empty_cmd[] = L"";
    LPWSTR cmd = GetCommandLineW();
    if (cmd) {
        if (*cmd == L'\"') {
            cmd++;
            while (*cmd && *cmd != L'\"') cmd++;
            if (*cmd == L'\"') cmd++;
        } else {
            while (*cmd && *cmd != L' ' && *cmd != L'\t') cmd++;
        }
        while (*cmd == L' ' || *cmd == L'\t') cmd++;
    }
    return wWinMain(hInstance, hPrevInstance, cmd ? cmd : empty_cmd, nShowCmd);
}
