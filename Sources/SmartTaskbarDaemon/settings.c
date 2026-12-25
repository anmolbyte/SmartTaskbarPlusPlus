#define _CRT_SECURE_NO_WARNINGS
#define COBJMACROS
#include "settings.h"
#include "json_util.h"
#include <objbase.h>
#include <shlobj.h>
#include <math.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static volatile LONG g_guidSeq = 0;
static volatile LONG g_tmpFileSeq = 0;

static INIT_ONCE g_csInitOnce = INIT_ONCE_STATIC_INIT;
static CRITICAL_SECTION g_settingsCs;

static BOOL CALLBACK init_cs_cb(PINIT_ONCE InitOnce, PVOID Parameter, PVOID *lpContext) {
    (void)InitOnce; (void)Parameter; (void)lpContext;
    InitializeCriticalSection(&g_settingsCs);
    return TRUE;
}

static void ensure_cs(void) {
    InitOnceExecuteOnce(&g_csInitOnce, init_cs_cb, NULL, NULL);
}

void settings_lock(void) {
    ensure_cs();
    EnterCriticalSection(&g_settingsCs);
}

void settings_unlock(void) {
    LeaveCriticalSection(&g_settingsCs);
}

AppSettings *settings_alloc_copy(const AppSettings *src) {
    AppSettings *copy = (AppSettings *)malloc(sizeof(AppSettings));
    if (!copy) return NULL;
    if (src) *copy = *src;
    else settings_get_default(copy);
    return copy;
}

/* Caller must NOT hold settings_lock(). */
bool settings_save_locked(const AppSettings *live_settings) {
    if (!live_settings) return false;
    settings_lock();
    AppSettings *snap = settings_alloc_copy(live_settings);
    settings_unlock();
    if (!snap) return false;
    bool ok = settings_save(snap);
    free(snap);
    return ok;
}

void settings_copy_str(char *dst, size_t max_len, const char *src) {
    if (!dst || max_len == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t len = strnlen(src, max_len - 1);
    if (len > 0) memmove(dst, src, len);
    dst[len] = '\0';
}

void utf8_to_wide(const char *src, wchar_t *dst, size_t dst_chars) {
    if (!dst || dst_chars == 0) return;
    memset(dst, 0, dst_chars * sizeof(wchar_t));
    if (!src || !*src) return;
    int n = MultiByteToWideChar(CP_UTF8, 0, src, -1, dst, (int)dst_chars);
    if (n <= 0) {
        /* Safe truncation preserving whole UTF-8/UTF-16 sequences without splitting surrogates */
        size_t pos = 0;
        const unsigned char *p = (const unsigned char *)src;
        while (*p && pos + 1 < dst_chars) {
            size_t seq_len = 1;
            if ((*p & 0x80) == 0) seq_len = 1;
            else if ((*p & 0xE0) == 0xC0) seq_len = 2;
            else if ((*p & 0xF0) == 0xE0) seq_len = 3;
            else if ((*p & 0xF8) == 0xF0) seq_len = 4;
            bool valid_seq = true;
            for (size_t i = 1; i < seq_len; i++) {
                if ((p[i] & 0xC0) != 0x80) { valid_seq = false; break; }
            }
            if (!valid_seq) { p++; continue; }
            wchar_t tmp[2];
            int wlen = MultiByteToWideChar(CP_UTF8, 0, (const char *)p, (int)seq_len, tmp, 2);
            if (wlen <= 0 || pos + (size_t)wlen >= dst_chars) break;
            for (int k = 0; k < wlen; k++) dst[pos++] = tmp[k];
            p += seq_len;
        }
        dst[pos] = L'\0';
    }
}

void wide_to_utf8(const wchar_t *src, char *dst, size_t dst_bytes) {
    if (!dst || dst_bytes == 0) return;
    memset(dst, 0, dst_bytes);
    if (!src || !*src) return;
    int n = WideCharToMultiByte(CP_UTF8, 0, src, -1, dst, (int)dst_bytes, NULL, NULL);
    if (n <= 0) {
        /* Safe truncation preserving whole UTF-8 sequences and surrogate pairs */
        size_t pos = 0;
        size_t i = 0;
        while (src[i] && pos + 1 < dst_bytes) {
            int wunits = 1;
            if (src[i] >= 0xD800 && src[i] <= 0xDBFF && src[i + 1] >= 0xDC00 && src[i + 1] <= 0xDFFF) {
                wunits = 2;
            }
            char tmp[4];
            int clen = WideCharToMultiByte(CP_UTF8, 0, &src[i], wunits, tmp, sizeof(tmp), NULL, NULL);
            if (clen <= 0 || pos + (size_t)clen >= dst_bytes) break;
            memcpy(dst + pos, tmp, (size_t)clen);
            pos += (size_t)clen;
            i += (size_t)wunits;
        }
        dst[pos] = '\0';
    }
}

void settings_generate_guid(char *out_buf, size_t max_len) {
    if (!out_buf || max_len == 0) return;
    GUID g;
    if (SUCCEEDED(CoCreateGuid(&g))) {
        snprintf(out_buf, max_len, "%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x",
                 g.Data1, g.Data2, g.Data3,
                 g.Data4[0], g.Data4[1], g.Data4[2], g.Data4[3],
                 g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
    } else {
        LONG seq = InterlockedIncrement(&g_guidSeq);
        snprintf(out_buf, max_len, "rule-%llu-%ld", (unsigned long long)GetTickCount64(), seq);
    }
}

void settings_format_now_utc_iso(char *out_buf, size_t max_len) {
    if (!out_buf || max_len == 0) return;
    SYSTEMTIME st;
    GetSystemTime(&st);
    snprintf(out_buf, max_len, "%04d-%02d-%02dT%02d:%02d:%02dZ",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
}

static bool parse_iso_utc_components(const char *iso, SYSTEMTIME *out_utc) {
    if (!iso || !*iso || !out_utc) return false;
    int yr = 0, mo = 0, dy = 0, hr = 0, mn = 0, sc = 0;
    if (sscanf(iso, "%d-%d-%dT%d:%d:%d", &yr, &mo, &dy, &hr, &mn, &sc) < 6) {
        return false;
    }
    if (yr < 1900 || yr > 9999 || mo < 1 || mo > 12 || dy < 1 || dy > 31 ||
        hr < 0 || hr > 23 || mn < 0 || mn > 59 || sc < 0 || sc > 59) return false;

    SYSTEMTIME st;
    memset(&st, 0, sizeof(st));
    st.wYear = (WORD)yr;
    st.wMonth = (WORD)mo;
    st.wDay = (WORD)dy;
    st.wHour = (WORD)hr;
    st.wMinute = (WORD)mn;
    st.wSecond = (WORD)sc;

    /* Check for explicit timezone offset like +08:00 or -08:00 after seconds/fraction */
    const char *t_part = strchr(iso, 'T');
    if (t_part) {
        const char *tz = strchr(t_part, '+');
        if (!tz) tz = strchr(t_part, '-');
        if (tz) {
            int tz_h = 0, tz_m = 0;
            char sign = *tz;
            const char *p = tz + 1;
            bool parsed_tz = false;
            if (p[0] >= '0' && p[0] <= '9' && p[1] >= '0' && p[1] <= '9') {
                if (p[2] == ':') {
                    parsed_tz = (sscanf(p, "%d:%d", &tz_h, &tz_m) >= 1);
                } else if (p[2] >= '0' && p[2] <= '9' && p[3] >= '0' && p[3] <= '9') {
                    tz_h = (p[0] - '0') * 10 + (p[1] - '0');
                    tz_m = (p[2] - '0') * 10 + (p[3] - '0');
                    parsed_tz = true;
                } else if (p[2] == '\0' || p[2] == 'Z' || p[2] == ' ') {
                    tz_h = (p[0] - '0') * 10 + (p[1] - '0');
                    parsed_tz = true;
                }
            }
            if (parsed_tz && tz_h >= 0 && tz_h <= 23 && tz_m >= 0 && tz_m <= 59) {
                FILETIME ft;
                if (SystemTimeToFileTime(&st, &ft)) {
                    ULARGE_INTEGER uli;
                    uli.LowPart = ft.dwLowDateTime;
                    uli.HighPart = ft.dwHighDateTime;
                    long long offset_sec = ((long long)tz_h * 3600LL) + ((long long)tz_m * 60LL);
                    long long delta_100ns = offset_sec * 10000000LL;
                    /* local = utc + offset => utc = local - offset */
                    if (sign == '+') uli.QuadPart -= (ULONGLONG)delta_100ns;
                    else uli.QuadPart += (ULONGLONG)delta_100ns;
                    ft.dwLowDateTime = uli.LowPart;
                    ft.dwHighDateTime = uli.HighPart;
                    FileTimeToSystemTime(&ft, &st);
                }
            }
        }
    }

    *out_utc = st;
    return true;
}

bool settings_parse_iso_to_filetime_utc(const char *iso, FILETIME *out_ft) {
    if (!out_ft) return false;
    SYSTEMTIME st;
    if (!parse_iso_utc_components(iso, &st)) return false;
    return SystemTimeToFileTime(&st, out_ft) != FALSE;
}

bool settings_parse_iso_to_systemtime_local(const char *iso, SYSTEMTIME *out_local) {
    if (!out_local) return false;
    SYSTEMTIME st_utc;
    if (!parse_iso_utc_components(iso, &st_utc)) return false;
    return SystemTimeToTzSpecificLocalTime(NULL, &st_utc, out_local) != FALSE;
}

void settings_get_default(AppSettings *settings) {
    if (!settings) return;
    memset(settings, 0, sizeof(AppSettings));
    settings->auto_mode = AUTO_MODE_AUTO;
    settings->show_taskbar_when_exit = true;
    settings->hide_taskbar_when_fullscreen = true;
    settings->start_on_login = false;
    settings->large_screen_threshold = 42.0;
    settings->disable_large_screen_override = true;
    settings->is_negative_enabled = false;
    strncpy(settings->active_color_effect, "Negative", sizeof(settings->active_color_effect) - 1);
    settings->color_temp_enabled = false;
    settings->color_temp_kelvin = 6500;
    settings->smooth_transitions = false;
    settings->smooth_transition_ms = 400;
    settings->pause_app_count = 0;
    settings->per_monitor_autohide = false;
    settings->taskbar_filter_mode = 0;
    settings->taskbar_filter_count = 0;
    settings->solar_enabled = false;
    settings->solar_latitude = 37.7749;
    settings->solar_longitude = -122.4194;
    settings->solar_day_brightness = 80;
    settings->solar_night_brightness = 25;
    settings->solar_day_kelvin = 6500;
    settings->solar_night_kelvin = 3400;
    settings->solar_transition_min = 30;
    settings->solar_control_brightness = true;
    settings->solar_control_kelvin = true;
    settings->solar_schedules_enabled = false;
    settings->solar_schedule_count = 0;
    settings->tray_icon_count = 0;
    settings->click_action = CLICK_ACTION_TOGGLE_INVERSION;
    settings->right_click_action = CLICK_ACTION_OPEN_MENU;
    settings->click_effect[0] = '\0';
    settings->right_click_effect[0] = '\0';
    settings->detection_mode = SCREEN_DETECTION_PRIMARY;
    settings->check_for_updates = true;
    settings->include_prereleases = false;
    settings->show_update_notification = true;
    settings->auto_install_updates = false;
    settings->show_update_badge = true;
    settings->update_frequency = UPDATE_FREQ_DAY;
    strncpy(settings->last_update_check, "0001-01-01T00:00:00", sizeof(settings->last_update_check) - 1);
    settings->skipped_version[0] = '\0';
    settings->use_points_for_brightness = false;
    settings->link_brightness = false;
    settings->scale_clamped_brightness = false;
    settings->idle_dim_enabled = false;
    settings->idle_dim_timeout_sec = 300;
    settings->idle_dim_level = 10;
    settings->schedules_enabled = false;
    settings->schedule_count = 0;
}

static INIT_ONCE g_pathInitOnce = INIT_ONCE_STATIC_INIT;
static wchar_t g_cachedSettingsPath[MAX_PATH] = L"";
static bool g_hasCachedSettingsPath = false;

static BOOL CALLBACK init_settings_path_cb(PINIT_ONCE InitOnce, PVOID Parameter, PVOID *lpContext) {
    (void)InitOnce; (void)Parameter; (void)lpContext;

    wchar_t appdata[MAX_PATH];
    wchar_t appdata_file[MAX_PATH] = L"";
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_APPDATA, NULL, 0, appdata))) {
        wchar_t dir[MAX_PATH];
        if (swprintf(dir, MAX_PATH, L"%ls\\SmartTaskbar", appdata) > 0) {
            CreateDirectoryW(dir, NULL);
            if (swprintf(appdata_file, MAX_PATH, L"%ls\\settings.json", dir) < 0) {
                appdata_file[0] = L'\0';
            }
        }
    }

    /* Check portable settings.json next to executable (only if writable) */
    wchar_t exe_path[MAX_PATH];
    DWORD exe_len = GetModuleFileNameW(NULL, exe_path, MAX_PATH);
    if (exe_len > 0 && exe_len < MAX_PATH) {
        wchar_t *last_slash = wcsrchr(exe_path, L'\\');
        if (last_slash) {
            *last_slash = L'\0';
            wchar_t local_json[MAX_PATH];
            if (swprintf(local_json, MAX_PATH, L"%ls\\settings.json", exe_path) < 0) {
                local_json[0] = L'\0';
            }
            DWORD attrs = local_json[0] ? GetFileAttributesW(local_json) : INVALID_FILE_ATTRIBUTES;
            if (attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY)) {
                HANDLE hTest = CreateFileW(local_json, GENERIC_READ | GENERIC_WRITE,
                                           FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
                if (hTest != INVALID_HANDLE_VALUE) {
                    CloseHandle(hTest);
                    wcsncpy(g_cachedSettingsPath, local_json, MAX_PATH - 1);
                    g_cachedSettingsPath[MAX_PATH - 1] = L'\0';
                    g_hasCachedSettingsPath = true;
                    return TRUE;
                } else if (appdata_file[0] && GetFileAttributesW(appdata_file) == INVALID_FILE_ATTRIBUTES) {
                    CopyFileW(local_json, appdata_file, TRUE);
                }
            }
        }
    }

    if (appdata_file[0]) {
        wcsncpy(g_cachedSettingsPath, appdata_file, MAX_PATH - 1);
        g_cachedSettingsPath[MAX_PATH - 1] = L'\0';
        g_hasCachedSettingsPath = true;
    }
    return TRUE;
}

bool settings_get_path(wchar_t *out_path, size_t max_len) {
    if (!out_path || max_len == 0) return false;
    InitOnceExecuteOnce(&g_pathInitOnce, init_settings_path_cb, NULL, NULL);
    if (!g_hasCachedSettingsPath) return false;
    wcsncpy(out_path, g_cachedSettingsPath, max_len - 1);
    out_path[max_len - 1] = L'\0';
    return true;
}

static bool json_as_bool(const JsonValue *v, bool def_val) {
    if (!v) return def_val;
    if (v->type == JSON_BOOL) return v->u.bool_val;
    if (v->type == JSON_NUMBER) return v->u.num_val != 0.0;
    return def_val;
}

static int json_as_int(const JsonValue *v, int def_val) {
    if (!v) return def_val;
    if (v->type == JSON_NUMBER) {
        double d = v->u.num_val;
        if (!isfinite(d) || d < (double)INT_MIN || d > (double)INT_MAX) return def_val;
        return (int)d;
    }
    if (v->type == JSON_STRING && v->u.str_val) return atoi(v->u.str_val);
    return def_val;
}

static void safe_copy_str(char *dst, size_t max_len, const char *src) {
    if (!dst || max_len == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t len = strlen(src);
    if (len >= max_len) len = max_len - 1;
    if (len > 0) memmove(dst, src, len);
    dst[len] = '\0';
}

static bool is_reserved_builtin_effect(const char *name) {
    static const char * const builtins[] = {
        "Identity",
        "Negative",
        "GrayScale",
        "Sepia",
        "Red",
        "HueShift180",
        "NegativeGrayScale",
        "NegativeSepia",
        "NegativeRed",
        "NegativeHueShift180",
        "NegativeHueShift180Variation1",
        "NegativeHueShift180Variation2",
        "NegativeHueShift180Variation3",
        "NegativeHueShift180Variation4"
    };
    if (!name || !*name) return false;
    for (size_t i = 0; i < sizeof(builtins) / sizeof(builtins[0]); i++) {
        if (_stricmp(name, builtins[i]) == 0) return true;
    }
    return false;
}

static bool has_any_known_settings_key(const JsonValue *root) {
    static const char * const keys[] = {
        "AutoModeType",
        "ShowTaskbarWhenExit",
        "HideTaskbarWhenFullscreen",
        "StartOnLogin",
        "LargeScreenThreshold",
        "DisableLargeScreenOverride",
        "IsNegativeModeEnabled",
        "ActiveColorEffect",
        "ColorTempEnabled",
        "ColorTempKelvin",
        "SmoothTransitions",
        "SmoothTransitionMs",
        "PauseApps",
        "PerMonitorAutoHide",
        "TaskbarFilterMode",
        "TaskbarFilterApps",
        "SolarEnabled",
        "SolarLatitude",
        "SolarLongitude",
        "SolarDayBrightness",
        "SolarNightBrightness",
        "SolarDayKelvin",
        "SolarNightKelvin",
        "SolarTransitionMin",
        "SolarControlBrightness",
        "SolarControlKelvin",
        "SolarSchedulesEnabled",
        "SolarSchedules",
        "TrayIcons",
        "ClickAction",
        "RightClickAction",
        "LargeScreenDetectionMode",
        "CheckForUpdates",
        "IncludePrereleases",
        "ShowUpdateNotification",
        "AutoInstallUpdates",
        "ShowUpdateBadge",
        "UpdateFrequency",
        "SkippedVersion",
        "UsePointsForBrightness",
        "LinkBrightness",
        "ScaleClampedBrightness",
        "IdleDimEnabled",
        "IdleDimTimeoutSec",
        "IdleDimLevel",
        "SchedulesEnabled",
        "BrightnessSchedules",
        "BrightnessShortcuts",
        "CustomColorMatrices",
        "KnownMonitors",
        "MonitorNicknames"
    };
    if (!root || root->type != JSON_OBJECT) return false;
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        if (json_object_get(root, keys[i]) != NULL) return true;
    }
    return false;
}

static void init_identity_matrix(float m[5][5]) {
    memset(m, 0, sizeof(float) * 25);
    for (int i = 0; i < 5; i++) m[i][i] = 1.0f;
}

static TrayClickAction parse_click_action(const JsonValue *v, TrayClickAction def_val) {
    if (!v) return def_val;
    if (v->type == JSON_STRING) {
        const char *cs = v->u.str_val;
        if (_stricmp(cs, "ToggleInversion") == 0 || strcmp(cs, "0") == 0) return CLICK_ACTION_TOGGLE_INVERSION;
        if (_stricmp(cs, "ToggleAutoMode") == 0 || strcmp(cs, "1") == 0)  return CLICK_ACTION_TOGGLE_AUTO_MODE;
        if (_stricmp(cs, "SetShowMode") == 0 || strcmp(cs, "2") == 0)     return CLICK_ACTION_SET_SHOW_MODE;
        if (_stricmp(cs, "SetHideMode") == 0 || strcmp(cs, "3") == 0)     return CLICK_ACTION_SET_HIDE_MODE;
        if (_stricmp(cs, "None") == 0 || strcmp(cs, "4") == 0)            return CLICK_ACTION_NONE;
        if (_stricmp(cs, "OpenMenu") == 0 || strcmp(cs, "5") == 0)        return CLICK_ACTION_OPEN_MENU;
        return def_val;
    }
    if (v->type == JSON_NUMBER) {
        int iv = json_as_int(v, -1);
        if (iv >= 0 && iv <= 5) return (TrayClickAction)iv;
    }
    return def_val;
}

static const char *click_action_to_str(TrayClickAction act) {
    switch (act) {
        case CLICK_ACTION_TOGGLE_AUTO_MODE: return "ToggleAutoMode";
        case CLICK_ACTION_SET_SHOW_MODE:    return "SetShowMode";
        case CLICK_ACTION_SET_HIDE_MODE:    return "SetHideMode";
        case CLICK_ACTION_NONE:             return "None";
        case CLICK_ACTION_OPEN_MENU:        return "OpenMenu";
        case CLICK_ACTION_TOGGLE_INVERSION:
        default:                            return "ToggleInversion";
    }
}

static int parse_icon_click_action(const JsonValue *v) {
    if (!v) return TRAY_CLICK_USE_GLOBAL;
    if (v->type == JSON_STRING && (_stricmp(v->u.str_val, "UseGlobal") == 0 || strcmp(v->u.str_val, "-1") == 0)) {
        return TRAY_CLICK_USE_GLOBAL;
    }
    if (v->type == JSON_NUMBER && json_as_int(v, TRAY_CLICK_USE_GLOBAL) < 0) {
        return TRAY_CLICK_USE_GLOBAL;
    }
    return (int)parse_click_action(v, (TrayClickAction)TRAY_CLICK_USE_GLOBAL);
}

static const char *icon_click_action_to_str(int act) {
    if (act < 0 || act > 5) return "UseGlobal";
    return click_action_to_str((TrayClickAction)act);
}

static bool parse_matrix_json(const JsonValue *v_mat, float out_m[5][5]) {
    if (!v_mat || v_mat->type != JSON_ARRAY) return false;
    init_identity_matrix(out_m);

    if (v_mat->u.arr.count == 5 && v_mat->u.arr.items[0] && v_mat->u.arr.items[0]->type == JSON_ARRAY) {
        for (int r = 0; r < 5; r++) {
            JsonValue *row = v_mat->u.arr.items[r];
            if (!row || row->type != JSON_ARRAY || row->u.arr.count != 5) return false;
            for (int c = 0; c < 5; c++) {
                JsonValue *cell = row->u.arr.items[c];
                if (!cell || cell->type != JSON_NUMBER || !isfinite(cell->u.num_val) || !isfinite((float)cell->u.num_val)) return false;
                out_m[r][c] = (float)cell->u.num_val;
            }
        }
        return true;
    }

    if (v_mat->u.arr.count == 25) {
        for (int i = 0; i < 25; i++) {
            JsonValue *cell = v_mat->u.arr.items[i];
            if (!cell || cell->type != JSON_NUMBER || !isfinite(cell->u.num_val) || !isfinite((float)cell->u.num_val)) return false;
            out_m[i / 5][i % 5] = (float)cell->u.num_val;
        }
        return true;
    }

    return false;
}

static bool settings_parse_json(const JsonValue *root, AppSettings *settings, bool require_known_key) {
    if (!root || root->type != JSON_OBJECT || !settings) return false;
    if (require_known_key && !has_any_known_settings_key(root)) return false;

    settings_get_default(settings);

    /* AutoModeType */
    JsonValue *v_auto = json_object_get(root, "AutoModeType");
    if (v_auto && v_auto->type == JSON_STRING) {
        settings->auto_mode = (_stricmp(v_auto->u.str_val, "None") == 0 || strcmp(v_auto->u.str_val, "0") == 0)
            ? AUTO_MODE_NONE : AUTO_MODE_AUTO;
    } else if (v_auto && v_auto->type == JSON_NUMBER) {
        settings->auto_mode = (json_as_int(v_auto, 1) == 0) ? AUTO_MODE_NONE : AUTO_MODE_AUTO;
    }

    settings->show_taskbar_when_exit = json_get_bool_member(root, "ShowTaskbarWhenExit", true);
    settings->hide_taskbar_when_fullscreen = json_get_bool_member(root, "HideTaskbarWhenFullscreen", true);
    settings->start_on_login = json_get_bool_member(root, "StartOnLogin", false);
    settings->large_screen_threshold = json_get_number_member(root, "LargeScreenThreshold", 42.0);
    if (!isfinite(settings->large_screen_threshold) ||
        settings->large_screen_threshold < 1.0 ||
        settings->large_screen_threshold > 200.0) {
        settings->large_screen_threshold = 42.0;
    }
    settings->disable_large_screen_override = json_get_bool_member(root, "DisableLargeScreenOverride", true);
    settings->is_negative_enabled = json_get_bool_member(root, "IsNegativeModeEnabled", false);

    const char *eff = json_get_string_member(root, "ActiveColorEffect", "Negative");
    safe_copy_str(settings->active_color_effect, sizeof(settings->active_color_effect),
                  (eff && *eff) ? eff : "Negative");

    settings->color_temp_enabled = json_get_bool_member(root, "ColorTempEnabled", false);
    settings->color_temp_kelvin = json_as_int(json_object_get(root, "ColorTempKelvin"), 6500);
    if (settings->color_temp_kelvin < 1900) settings->color_temp_kelvin = 1900;
    if (settings->color_temp_kelvin > 6500) settings->color_temp_kelvin = 6500;
    settings->smooth_transitions = json_get_bool_member(root, "SmoothTransitions", false);
    settings->smooth_transition_ms = json_as_int(json_object_get(root, "SmoothTransitionMs"), 400);
    if (settings->smooth_transition_ms < 100) settings->smooth_transition_ms = 100;
    if (settings->smooth_transition_ms > 3000) settings->smooth_transition_ms = 3000;
    settings->per_monitor_autohide = json_get_bool_member(root, "PerMonitorAutoHide", false);
    settings->taskbar_filter_mode = json_as_int(json_object_get(root, "TaskbarFilterMode"), 0);
    if (settings->taskbar_filter_mode < 0 || settings->taskbar_filter_mode > 2) settings->taskbar_filter_mode = 0;

    JsonValue *v_tf = json_object_get(root, "TaskbarFilterApps");
    if (v_tf && v_tf->type == JSON_ARRAY) {
        for (size_t i = 0; i < v_tf->u.arr.count && settings->taskbar_filter_count < MAX_TASKBAR_FILTER_APPS; i++) {
            JsonValue *item = v_tf->u.arr.items[i];
            if (!item || item->type != JSON_STRING || !item->u.str_val || !*item->u.str_val) continue;
            safe_copy_str(settings->taskbar_filter_apps[settings->taskbar_filter_count++], 64, item->u.str_val);
        }
    }

    JsonValue *v_pa = json_object_get(root, "PauseApps");
    if (v_pa && v_pa->type == JSON_ARRAY) {
        for (size_t i = 0; i < v_pa->u.arr.count && settings->pause_app_count < MAX_PAUSE_APPS; i++) {
            JsonValue *item = v_pa->u.arr.items[i];
            if (!item || item->type != JSON_STRING || !item->u.str_val || !*item->u.str_val) continue;
            safe_copy_str(settings->pause_apps[settings->pause_app_count++], 64, item->u.str_val);
        }
    }

    settings->solar_enabled = json_get_bool_member(root, "SolarEnabled", false);
    settings->solar_latitude = json_get_number_member(root, "SolarLatitude", 37.7749);
    if (!isfinite(settings->solar_latitude) || settings->solar_latitude < -90.0 || settings->solar_latitude > 90.0) {
        settings->solar_latitude = 37.7749;
    }
    settings->solar_longitude = json_get_number_member(root, "SolarLongitude", -122.4194);
    if (!isfinite(settings->solar_longitude) || settings->solar_longitude < -180.0 || settings->solar_longitude > 180.0) {
        settings->solar_longitude = -122.4194;
    }
    settings->solar_day_brightness = json_as_int(json_object_get(root, "SolarDayBrightness"), 80);
    if (settings->solar_day_brightness < 0) settings->solar_day_brightness = 0;
    if (settings->solar_day_brightness > 100) settings->solar_day_brightness = 100;
    settings->solar_night_brightness = json_as_int(json_object_get(root, "SolarNightBrightness"), 25);
    if (settings->solar_night_brightness < 0) settings->solar_night_brightness = 0;
    if (settings->solar_night_brightness > 100) settings->solar_night_brightness = 100;
    settings->solar_day_kelvin = json_as_int(json_object_get(root, "SolarDayKelvin"), 6500);
    if (settings->solar_day_kelvin < 1900) settings->solar_day_kelvin = 1900;
    if (settings->solar_day_kelvin > 6500) settings->solar_day_kelvin = 6500;
    settings->solar_night_kelvin = json_as_int(json_object_get(root, "SolarNightKelvin"), 3400);
    if (settings->solar_night_kelvin < 1900) settings->solar_night_kelvin = 1900;
    if (settings->solar_night_kelvin > 6500) settings->solar_night_kelvin = 6500;
    settings->solar_transition_min = json_as_int(json_object_get(root, "SolarTransitionMin"), 30);
    if (settings->solar_transition_min < 0) settings->solar_transition_min = 0;
    if (settings->solar_transition_min > 180) settings->solar_transition_min = 180;
    settings->solar_control_brightness = json_get_bool_member(root, "SolarControlBrightness", true);
    settings->solar_control_kelvin = json_get_bool_member(root, "SolarControlKelvin", true);
    settings->solar_schedules_enabled = json_get_bool_member(root, "SolarSchedulesEnabled", false);
    JsonValue *v_ss = json_object_get(root, "SolarSchedules");
    if (v_ss && v_ss->type == JSON_ARRAY) {
        for (size_t i = 0; i < v_ss->u.arr.count && settings->solar_schedule_count < MAX_SOLAR_SCHEDULE_RULES; i++) {
            JsonValue *item = v_ss->u.arr.items[i];
            if (!item || item->type != JSON_OBJECT) continue;
            SolarScheduleRule *sr = &settings->solar_schedules[settings->solar_schedule_count++];
            memset(sr, 0, sizeof(*sr));
            const char *id = json_get_string_member(item, "Id", "");
            if (id && id[0]) safe_copy_str(sr->id, sizeof(sr->id), id);
            else snprintf(sr->id, sizeof(sr->id), "solar_%d", settings->solar_schedule_count);
            sr->enabled = json_get_bool_member(item, "Enabled", true);
            sr->hour = json_as_int(json_object_get(item, "Hour"), 20);
            if (sr->hour < 0) sr->hour = 0;
            if (sr->hour > 23) sr->hour = 23;
            sr->minute = json_as_int(json_object_get(item, "Minute"), 0);
            if (sr->minute < 0) sr->minute = 0;
            if (sr->minute > 59) sr->minute = 59;
            sr->kelvin = json_as_int(json_object_get(item, "Kelvin"), 3400);
            if (sr->kelvin < 1900) sr->kelvin = 1900;
            if (sr->kelvin > 6500) sr->kelvin = 6500;
        }
    }

    JsonValue *v_ti = json_object_get(root, "TrayIcons");
    if (v_ti && v_ti->type == JSON_ARRAY) {
        for (size_t i = 0; i < v_ti->u.arr.count && settings->tray_icon_count < MAX_TRAY_ICONS; i++) {
            JsonValue *item = v_ti->u.arr.items[i];
            if (!item || item->type != JSON_OBJECT) continue;
            TrayIconConfig *ti = &settings->tray_icons[settings->tray_icon_count++];
            memset(ti, 0, sizeof(*ti));
            int m = json_as_int(json_object_get(item, "Metric"), 0);
            if (m < 0 || m > 4) m = 0;
            ti->metric = (TrayIconMetric)m;
            const char *tid = json_get_string_member(item, "TargetMonitorId", "PRIMARY");
            safe_copy_str(ti->target_monitor_id, sizeof(ti->target_monitor_id), (tid && tid[0]) ? tid : "PRIMARY");
            ti->text_color = (DWORD)json_as_int(json_object_get(item, "TextColor"), (int)RGB(255, 255, 255));
            const char *fn = json_get_string_member(item, "FontName", "Segoe UI");
            safe_copy_str(ti->font_name, sizeof(ti->font_name), (fn && fn[0]) ? fn : "Segoe UI");
            ti->hide_when_display_hidden = json_get_bool_member(item, "HideWhenDisplayHidden", true);
            ti->click_action = parse_icon_click_action(json_object_get(item, "ClickAction"));
            ti->right_click_action = parse_icon_click_action(json_object_get(item, "RightClickAction"));
            safe_copy_str(ti->click_effect, sizeof(ti->click_effect), json_get_string_member(item, "ClickEffect", ""));
            safe_copy_str(ti->right_click_effect, sizeof(ti->right_click_effect), json_get_string_member(item, "RightClickEffect", ""));
        }
    }

    /* ClickAction (Left Click) & RightClickAction (Right Click) */
    settings->click_action = parse_click_action(json_object_get(root, "ClickAction"), CLICK_ACTION_TOGGLE_INVERSION);
    settings->right_click_action = parse_click_action(json_object_get(root, "RightClickAction"), CLICK_ACTION_OPEN_MENU);
    safe_copy_str(settings->click_effect, sizeof(settings->click_effect), json_get_string_member(root, "ClickEffect", ""));
    safe_copy_str(settings->right_click_effect, sizeof(settings->right_click_effect), json_get_string_member(root, "RightClickEffect", ""));

    /* LargeScreenDetectionMode */
    JsonValue *v_det = json_object_get(root, "LargeScreenDetectionMode");
    if (v_det && v_det->type == JSON_STRING) {
        settings->detection_mode = (_stricmp(v_det->u.str_val, "AnyMonitor") == 0 || strcmp(v_det->u.str_val, "1") == 0)
            ? SCREEN_DETECTION_ANY : SCREEN_DETECTION_PRIMARY;
    } else if (v_det && v_det->type == JSON_NUMBER) {
        settings->detection_mode = (json_as_int(v_det, 0) == 1) ? SCREEN_DETECTION_ANY : SCREEN_DETECTION_PRIMARY;
    }

    settings->check_for_updates = json_get_bool_member(root, "CheckForUpdates", true);
    settings->include_prereleases = json_get_bool_member(root, "IncludePrereleases", false);
    settings->show_update_notification = json_get_bool_member(root, "ShowUpdateNotification", true);
    settings->auto_install_updates = json_get_bool_member(root, "AutoInstallUpdates", false);
    settings->show_update_badge = json_get_bool_member(root, "ShowUpdateBadge", true);

    /* UpdateFrequency */
    JsonValue *v_uf = json_object_get(root, "UpdateFrequency");
    if (v_uf && v_uf->type == JSON_STRING) {
        const char *us = v_uf->u.str_val;
        if (_stricmp(us, "Hour") == 0 || strcmp(us, "0") == 0) settings->update_frequency = UPDATE_FREQ_HOUR;
        else if (_stricmp(us, "Week") == 0 || strcmp(us, "2") == 0) settings->update_frequency = UPDATE_FREQ_WEEK;
        else if (_stricmp(us, "Month") == 0 || strcmp(us, "3") == 0) settings->update_frequency = UPDATE_FREQ_MONTH;
        else settings->update_frequency = UPDATE_FREQ_DAY;
    } else if (v_uf && v_uf->type == JSON_NUMBER) {
        int iv = json_as_int(v_uf, -1);
        if (iv >= 0 && iv <= 3) settings->update_frequency = (UpdateFrequency)iv;
    }

    const char *luc = json_get_string_member(root, "LastUpdateCheck", "0001-01-01T00:00:00");
    safe_copy_str(settings->last_update_check, sizeof(settings->last_update_check), luc);

    const char *skip = json_get_string_member(root, "SkippedVersion", "");
    safe_copy_str(settings->skipped_version, sizeof(settings->skipped_version), skip);

    settings->use_points_for_brightness = json_get_bool_member(root, "UsePointsForBrightness", false);
    settings->link_brightness = json_get_bool_member(root, "LinkBrightness", false);
    settings->scale_clamped_brightness = json_get_bool_member(root, "ScaleClampedBrightness", false);

    settings->idle_dim_enabled = json_get_bool_member(root, "IdleDimEnabled", false);
    settings->idle_dim_timeout_sec = json_as_int(json_object_get(root, "IdleDimTimeoutSec"), 300);
    if (settings->idle_dim_timeout_sec < 10) settings->idle_dim_timeout_sec = 10;
    if (settings->idle_dim_timeout_sec > 86400) settings->idle_dim_timeout_sec = 86400;
    settings->idle_dim_level = json_as_int(json_object_get(root, "IdleDimLevel"), 10);
    if (settings->idle_dim_level < 0) settings->idle_dim_level = 0;
    if (settings->idle_dim_level > 100) settings->idle_dim_level = 100;

    settings->schedules_enabled = json_get_bool_member(root, "SchedulesEnabled", false);
    JsonValue *v_sched = json_object_get(root, "BrightnessSchedules");
    if (v_sched && v_sched->type == JSON_ARRAY) {
        for (size_t i = 0; i < v_sched->u.arr.count && settings->schedule_count < MAX_SCHEDULE_RULES; i++) {
            JsonValue *item = v_sched->u.arr.items[i];
            if (!item || item->type != JSON_OBJECT) continue;

            BrightnessScheduleRule *sr = &settings->schedules[settings->schedule_count];
            memset(sr, 0, sizeof(*sr));

            const char *sid = json_get_string_member(item, "Id", "");
            if (*sid) safe_copy_str(sr->id, sizeof(sr->id), sid);
            else settings_generate_guid(sr->id, sizeof(sr->id));
            for (int k = 0; k < settings->schedule_count; k++) {
                if (strcmp(settings->schedules[k].id, sr->id) == 0) {
                    settings_generate_guid(sr->id, sizeof(sr->id));
                    break;
                }
            }

            sr->enabled = json_as_bool(json_object_get(item, "Enabled"), true);
            sr->hour = json_as_int(json_object_get(item, "Hour"), 22);
            if (sr->hour < 0) sr->hour = 0;
            if (sr->hour > 23) sr->hour = 23;
            sr->minute = json_as_int(json_object_get(item, "Minute"), 0);
            if (sr->minute < 0) sr->minute = 0;
            if (sr->minute > 59) sr->minute = 59;
            sr->brightness = json_as_int(json_object_get(item, "Brightness"), 50);
            if (sr->brightness < 0) sr->brightness = 0;
            if (sr->brightness > 100) sr->brightness = 100;

            safe_copy_str(sr->target_monitor_id, sizeof(sr->target_monitor_id),
                          json_get_string_member(item, "TargetMonitorId", "ALL"));
            if (!sr->target_monitor_id[0]) safe_copy_str(sr->target_monitor_id, sizeof(sr->target_monitor_id), "ALL");

            JsonValue *vea = json_object_get(item, "EffectAction");
            sr->effect_action = SCHED_EFFECT_NONE;
            if (vea && vea->type == JSON_STRING) {
                if (_stricmp(vea->u.str_val, "Off") == 0 || strcmp(vea->u.str_val, "1") == 0) sr->effect_action = SCHED_EFFECT_OFF;
                else if (_stricmp(vea->u.str_val, "Set") == 0 || strcmp(vea->u.str_val, "2") == 0) sr->effect_action = SCHED_EFFECT_SET;
            } else if (vea && vea->type == JSON_NUMBER) {
                int ev = json_as_int(vea, 0);
                if (ev >= 0 && ev <= 2) sr->effect_action = (ScheduleEffectAction)ev;
            }

            safe_copy_str(sr->effect_name, sizeof(sr->effect_name),
                          json_get_string_member(item, "EffectName", ""));
            if (sr->effect_action == SCHED_EFFECT_SET && !sr->effect_name[0]) {
                safe_copy_str(sr->effect_name, sizeof(sr->effect_name), "Negative");
            }
            settings->schedule_count++;
        }
    }

    /* CustomColorMatrices */
    JsonValue *v_cm = json_object_get(root, "CustomColorMatrices");
    if (v_cm && v_cm->type == JSON_ARRAY) {
        for (size_t i = 0; i < v_cm->u.arr.count && settings->custom_matrix_count < MAX_CUSTOM_MATRICES; i++) {
            JsonValue *item = v_cm->u.arr.items[i];
            if (!item || item->type != JSON_OBJECT) continue;

            const char *raw_name = json_get_string_member(item, "Name", "");
            while (*raw_name == ' ' || *raw_name == '\t') raw_name++;
            char name[64];
            safe_copy_str(name, sizeof(name), raw_name);
            size_t nlen = strlen(name);
            while (nlen > 0 && (name[nlen - 1] == ' ' || name[nlen - 1] == '\t')) name[--nlen] = '\0';
            if (!name[0] || is_reserved_builtin_effect(name)) continue;

            bool dup = false;
            for (int k = 0; k < settings->custom_matrix_count; k++) {
                if (_stricmp(settings->custom_matrices[k].name, name) == 0) {
                    dup = true;
                    break;
                }
            }
            if (dup) continue;

            float mat[5][5];
            if (!parse_matrix_json(json_object_get(item, "Matrix"), mat)) continue;

            CustomColorMatrix *cm = &settings->custom_matrices[settings->custom_matrix_count++];
            memset(cm, 0, sizeof(*cm));
            safe_copy_str(cm->name, sizeof(cm->name), name);
            memcpy(cm->matrix, mat, sizeof(mat));
        }
    }

    /* BrightnessShortcuts */
    JsonValue *v_sc = json_object_get(root, "BrightnessShortcuts");
    if (v_sc && v_sc->type == JSON_ARRAY) {
        for (size_t i = 0; i < v_sc->u.arr.count && settings->shortcut_count < MAX_SHORTCUT_RULES; i++) {
            JsonValue *item = v_sc->u.arr.items[i];
            if (!item || item->type != JSON_OBJECT) continue;

            BrightnessShortcutRule *r = &settings->shortcuts[settings->shortcut_count];
            memset(r, 0, sizeof(BrightnessShortcutRule));

            const char *id = json_get_string_member(item, "Id", "");
            if (*id) safe_copy_str(r->id, sizeof(r->id), id);
            else settings_generate_guid(r->id, sizeof(r->id));

            for (int k = 0; k < settings->shortcut_count; k++) {
                if (strcmp(settings->shortcuts[k].id, r->id) == 0) {
                    settings_generate_guid(r->id, sizeof(r->id));
                    break;
                }
            }

            safe_copy_str(r->accelerator, sizeof(r->accelerator), json_get_string_member(item, "Accelerator", ""));
            safe_copy_str(r->target_monitor_id, sizeof(r->target_monitor_id), json_get_string_member(item, "TargetMonitorId", "ALL"));
            if (!r->target_monitor_id[0]) safe_copy_str(r->target_monitor_id, sizeof(r->target_monitor_id), "ALL");

            JsonValue *vf = json_object_get(item, "Feature");
            r->feature = DDC_FEATURE_BRIGHTNESS;
            if (vf && vf->type == JSON_STRING) {
                const char *fs = vf->u.str_val;
                if (_stricmp(fs, "Contrast") == 0 || strcmp(fs, "1") == 0) r->feature = DDC_FEATURE_CONTRAST;
                else if (_stricmp(fs, "Volume") == 0 || _stricmp(fs, "SpeakerVolume") == 0 || strcmp(fs, "2") == 0) r->feature = DDC_FEATURE_VOLUME;
                else if (_stricmp(fs, "PowerMode") == 0 || _stricmp(fs, "Power") == 0 || strcmp(fs, "3") == 0) r->feature = DDC_FEATURE_POWER_MODE;
                else if (_stricmp(fs, "InputSource") == 0 || _stricmp(fs, "Input") == 0 || strcmp(fs, "4") == 0) r->feature = DDC_FEATURE_INPUT_SOURCE;
            } else if (vf && vf->type == JSON_NUMBER) {
                int fv = json_as_int(vf, -1);
                if (fv >= 0 && fv <= 4) r->feature = (DdcFeatureType)fv;
            }

            JsonValue *va = json_object_get(item, "Action");
            if (va && va->type == JSON_STRING) {
                if (_stricmp(va->u.str_val, "Decrease") == 0 || strcmp(va->u.str_val, "1") == 0) r->action = SHORTCUT_DECREASE;
                else if (_stricmp(va->u.str_val, "SetTo") == 0 || strcmp(va->u.str_val, "2") == 0) r->action = SHORTCUT_SET_TO;
                else if (_stricmp(va->u.str_val, "Toggle") == 0 || strcmp(va->u.str_val, "3") == 0) r->action = SHORTCUT_TOGGLE;
                else r->action = SHORTCUT_INCREASE;
            } else if (va && va->type == JSON_NUMBER) {
                int av = json_as_int(va, -1);
                if (av >= 0 && av <= 3) r->action = (ShortcutAction)av;
            }

            if (r->feature == DDC_FEATURE_POWER_MODE) {
                if (r->action != SHORTCUT_SET_TO && r->action != SHORTCUT_TOGGLE) {
                    r->action = SHORTCUT_SET_TO;
                }
                JsonValue *vv = json_object_get(item, "Value");
                if (vv && vv->type == JSON_STRING) {
                    if (_stricmp(vv->u.str_val, "On") == 0) r->value = 1;
                    else if (_stricmp(vv->u.str_val, "Standby") == 0) r->value = 2;
                    else if (_stricmp(vv->u.str_val, "Suspend") == 0) r->value = 3;
                    else if (_stricmp(vv->u.str_val, "HardOff") == 0) r->value = 5;
                    else if (_stricmp(vv->u.str_val, "Off") == 0) r->value = 4;
                    else r->value = atoi(vv->u.str_val);
                } else {
                    r->value = json_as_int(vv, 4);
                }
                if (r->value < 1 || r->value > 5) r->value = 4;
            } else if (r->feature == DDC_FEATURE_INPUT_SOURCE) {
                r->action = SHORTCUT_SET_TO;
                JsonValue *vv = json_object_get(item, "Value");
                if (vv && vv->type == JSON_STRING && vv->u.str_val) {
                    const char *is = vv->u.str_val;
                    if (_stricmp(is, "VGA1") == 0) r->value = 0x01;
                    else if (_stricmp(is, "VGA2") == 0) r->value = 0x02;
                    else if (_stricmp(is, "DVI1") == 0) r->value = 0x03;
                    else if (_stricmp(is, "DVI2") == 0) r->value = 0x04;
                    else if (_stricmp(is, "DP1") == 0) r->value = 0x0F;
                    else if (_stricmp(is, "DP2") == 0) r->value = 0x10;
                    else if (_stricmp(is, "HDMI1") == 0) r->value = 0x11;
                    else if (_stricmp(is, "HDMI2") == 0) r->value = 0x12;
                    else if (_stricmp(is, "HDMI3") == 0) r->value = 0x13;
                    else if (_stricmp(is, "USBC") == 0) r->value = 0x1B;
                    else r->value = (int)strtol(is, NULL, 0);
                } else {
                    r->value = json_as_int(vv, 0x0F);
                }
                if (r->value < 1 || r->value > 255) r->value = 0x0F;
            } else {
                if (r->action == SHORTCUT_TOGGLE) r->action = SHORTCUT_SET_TO;
                r->value = json_as_int(json_object_get(item, "Value"), 5);
                if (r->action == SHORTCUT_SET_TO) {
                    if (r->value < 0) r->value = 0;
                } else {
                    if (r->value < 1) r->value = 1;
                }
                if (r->value > 100) r->value = 100;
            }

            const char *unit = json_get_string_member(item, "Unit", "%");
            safe_copy_str(r->unit, sizeof(r->unit), (strcmp(unit, "pts") == 0) ? "pts" : "%");

            safe_copy_str(r->modifiers, sizeof(r->modifiers), json_get_string_member(item, "Modifiers", "Control"));
            safe_copy_str(r->key, sizeof(r->key), json_get_string_member(item, "Key", "None"));
            r->enabled = json_as_bool(json_object_get(item, "Enabled"), true);

            settings->shortcut_count++;
        }
    }

    /* KnownMonitors */
    JsonValue *v_km = json_object_get(root, "KnownMonitors");
    if (v_km && v_km->type == JSON_ARRAY) {
        for (size_t i = 0; i < v_km->u.arr.count && settings->known_monitor_count < MAX_KNOWN_MONITORS; i++) {
            JsonValue *item = v_km->u.arr.items[i];
            if (!item || item->type != JSON_OBJECT) continue;

            const char *hw = json_get_string_member(item, "HardwareId", "");
            if (!hw || !*hw) continue;

            int existing_idx = -1;
            for (int k = 0; k < settings->known_monitor_count; k++) {
                if (_stricmp(settings->known_monitors[k].hardware_id, hw) == 0) {
                    existing_idx = k;
                    break;
                }
            }
            if (existing_idx >= 0) {
                const char *nick = json_get_string_member(item, "Nickname", "");
                if (!settings->known_monitors[existing_idx].nickname[0] && nick && *nick) {
                    safe_copy_str(settings->known_monitors[existing_idx].nickname,
                                  sizeof(settings->known_monitors[existing_idx].nickname), nick);
                    safe_copy_str(settings->known_monitors[existing_idx].display_name,
                                  sizeof(settings->known_monitors[existing_idx].display_name), nick);
                }
                double cdiag = json_get_number_member(item, "CustomDiagonalInches", 0.0);
                if (isfinite(cdiag) && cdiag >= 1.0 && cdiag <= 200.0 &&
                    settings->known_monitors[existing_idx].custom_diagonal_inches <= 0.0) {
                    settings->known_monitors[existing_idx].custom_diagonal_inches = cdiag;
                }
                continue;
            }

            KnownMonitorEntry *m = &settings->known_monitors[settings->known_monitor_count];
            memset(m, 0, sizeof(KnownMonitorEntry));
            safe_copy_str(m->hardware_id, sizeof(m->hardware_id), hw);
            safe_copy_str(m->legacy_id, sizeof(m->legacy_id), json_get_string_member(item, "LegacyHardwareId", ""));
            safe_copy_str(m->device_name, sizeof(m->device_name), json_get_string_member(item, "DeviceName", ""));
            safe_copy_str(m->system_model_name, sizeof(m->system_model_name), json_get_string_member(item, "SystemModelName", "Monitor"));
            safe_copy_str(m->nickname, sizeof(m->nickname), json_get_string_member(item, "Nickname", ""));
            m->is_internal = json_as_bool(json_object_get(item, "IsInternal"), false);
            double cdiag = json_get_number_member(item, "CustomDiagonalInches", 0.0);
            m->custom_diagonal_inches = (isfinite(cdiag) && cdiag >= 1.0 && cdiag <= 200.0) ? cdiag : 0.0;
            int cmin = json_as_int(json_object_get(item, "MinBrightness"), 0);
            int cmax = json_as_int(json_object_get(item, "MaxBrightness"), 100);
            if (cmin < 0) cmin = 0;
            if (cmin > 100) cmin = 100;
            if (cmax < 0) cmax = 0;
            if (cmax > 100) cmax = 100;
            if (cmin > cmax) { int tmp = cmin; cmin = cmax; cmax = tmp; }
            m->clamp_min = cmin;
            m->clamp_max = cmax;
            safe_copy_str(m->first_seen, sizeof(m->first_seen), json_get_string_member(item, "FirstSeen", ""));
            safe_copy_str(m->last_seen, sizeof(m->last_seen), json_get_string_member(item, "LastSeen", ""));
            const char *disp = json_get_string_member(item, "DisplayName", "");
            if (m->nickname[0]) safe_copy_str(m->display_name, sizeof(m->display_name), m->nickname);
            else if (*disp) safe_copy_str(m->display_name, sizeof(m->display_name), disp);
            else safe_copy_str(m->display_name, sizeof(m->display_name), m->system_model_name);

            settings->known_monitor_count++;
        }
    }

    /* Merge MonitorNicknames dictionary */
    JsonValue *v_mn = json_object_get(root, "MonitorNicknames");
    if (v_mn && v_mn->type == JSON_OBJECT) {
        for (size_t i = 0; i < v_mn->u.obj.count; i++) {
            const char *hw = v_mn->u.obj.members[i].key;
            JsonValue *nv = v_mn->u.obj.members[i].value;
            if (!hw || !*hw || !nv || nv->type != JSON_STRING) continue;
            const char *nick = nv->u.str_val ? nv->u.str_val : "";

            bool found = false;
            for (int k = 0; k < settings->known_monitor_count; k++) {
                if (_stricmp(settings->known_monitors[k].hardware_id, hw) == 0) {
                    found = true;
                    if (!settings->known_monitors[k].nickname[0] && *nick) {
                        safe_copy_str(settings->known_monitors[k].nickname, sizeof(settings->known_monitors[k].nickname), nick);
                        safe_copy_str(settings->known_monitors[k].display_name, sizeof(settings->known_monitors[k].display_name), nick);
                    }
                    break;
                }
            }
            if (!found && *nick && settings->known_monitor_count < MAX_KNOWN_MONITORS) {
                KnownMonitorEntry *m = &settings->known_monitors[settings->known_monitor_count++];
                memset(m, 0, sizeof(KnownMonitorEntry));
                safe_copy_str(m->hardware_id, sizeof(m->hardware_id), hw);
                m->is_internal = (_strnicmp(hw, "WMI_", 4) == 0);
                m->clamp_min = 0;
                m->clamp_max = 100;
                safe_copy_str(m->system_model_name, sizeof(m->system_model_name), nick);
                safe_copy_str(m->nickname, sizeof(m->nickname), nick);
                safe_copy_str(m->display_name, sizeof(m->display_name), nick);
            }
        }
    }

    return true;
}

static bool json_set_owned(JsonValue *obj, const char *key, JsonValue *val) {
    if (!val) return false;
    if (!json_object_set(obj, key, val)) {
        json_free(val);
        return false;
    }
    return true;
}

static bool json_append_owned(JsonValue *arr, JsonValue *val) {
    if (!val) return false;
    if (!json_array_append(arr, val)) {
        json_free(val);
        return false;
    }
    return true;
}

static JsonValue *settings_build_json(const AppSettings *settings, JsonValue *existing_root) {
    JsonValue *root = existing_root;
    if (!root || root->type != JSON_OBJECT) {
        json_free(root);
        root = json_new_object();
    }
    if (!root) return NULL;

    bool ok = true;
    ok = ok && json_set_owned(root, "AutoModeType", json_new_string(settings->auto_mode == AUTO_MODE_AUTO ? "Auto" : "None"));
    ok = ok && json_set_owned(root, "ShowTaskbarWhenExit", json_new_bool(settings->show_taskbar_when_exit));
    ok = ok && json_set_owned(root, "HideTaskbarWhenFullscreen", json_new_bool(settings->hide_taskbar_when_fullscreen));
    ok = ok && json_set_owned(root, "StartOnLogin", json_new_bool(settings->start_on_login));
    ok = ok && json_set_owned(root, "LargeScreenThreshold", json_new_number(settings->large_screen_threshold));
    ok = ok && json_set_owned(root, "DisableLargeScreenOverride", json_new_bool(settings->disable_large_screen_override));
    ok = ok && json_set_owned(root, "IsNegativeModeEnabled", json_new_bool(settings->is_negative_enabled));
    ok = ok && json_set_owned(root, "ActiveColorEffect", json_new_string(settings->active_color_effect));
    ok = ok && json_set_owned(root, "ColorTempEnabled", json_new_bool(settings->color_temp_enabled));
    ok = ok && json_set_owned(root, "ColorTempKelvin", json_new_number((double)settings->color_temp_kelvin));
    ok = ok && json_set_owned(root, "SmoothTransitions", json_new_bool(settings->smooth_transitions));
    ok = ok && json_set_owned(root, "SmoothTransitionMs", json_new_number((double)settings->smooth_transition_ms));
    ok = ok && json_set_owned(root, "PerMonitorAutoHide", json_new_bool(settings->per_monitor_autohide));
    ok = ok && json_set_owned(root, "TaskbarFilterMode", json_new_number((double)settings->taskbar_filter_mode));
    ok = ok && json_set_owned(root, "SolarEnabled", json_new_bool(settings->solar_enabled));
    ok = ok && json_set_owned(root, "SolarLatitude", json_new_number(settings->solar_latitude));
    ok = ok && json_set_owned(root, "SolarLongitude", json_new_number(settings->solar_longitude));
    ok = ok && json_set_owned(root, "SolarDayBrightness", json_new_number((double)settings->solar_day_brightness));
    ok = ok && json_set_owned(root, "SolarNightBrightness", json_new_number((double)settings->solar_night_brightness));
    ok = ok && json_set_owned(root, "SolarDayKelvin", json_new_number((double)settings->solar_day_kelvin));
    ok = ok && json_set_owned(root, "SolarNightKelvin", json_new_number((double)settings->solar_night_kelvin));
    ok = ok && json_set_owned(root, "SolarTransitionMin", json_new_number((double)settings->solar_transition_min));
    ok = ok && json_set_owned(root, "SolarControlBrightness", json_new_bool(settings->solar_control_brightness));
    ok = ok && json_set_owned(root, "SolarControlKelvin", json_new_bool(settings->solar_control_kelvin));
    ok = ok && json_set_owned(root, "SolarSchedulesEnabled", json_new_bool(settings->solar_schedules_enabled));
    if (!ok) { json_free(root); return NULL; }

    JsonValue *arr_ss = json_new_array();
    if (!arr_ss) { json_free(root); return NULL; }
    for (int i = 0; i < settings->solar_schedule_count && i < MAX_SOLAR_SCHEDULE_RULES; i++) {
        const SolarScheduleRule *sr = &settings->solar_schedules[i];
        JsonValue *obj = json_new_object();
        if (!obj) { json_free(arr_ss); json_free(root); return NULL; }
        bool sok = true;
        sok = sok && json_set_owned(obj, "Id", json_new_string(sr->id));
        sok = sok && json_set_owned(obj, "Enabled", json_new_bool(sr->enabled));
        sok = sok && json_set_owned(obj, "Hour", json_new_number((double)sr->hour));
        sok = sok && json_set_owned(obj, "Minute", json_new_number((double)sr->minute));
        sok = sok && json_set_owned(obj, "Kelvin", json_new_number((double)sr->kelvin));
        if (!sok || !json_append_owned(arr_ss, obj)) {
            if (!sok) json_free(obj);
            json_free(arr_ss);
            json_free(root);
            return NULL;
        }
    }
    if (!json_set_owned(root, "SolarSchedules", arr_ss)) { json_free(root); return NULL; }

    JsonValue *arr_ti = json_new_array();
    if (!arr_ti) { json_free(root); return NULL; }
    for (int i = 0; i < settings->tray_icon_count && i < MAX_TRAY_ICONS; i++) {
        const TrayIconConfig *ti = &settings->tray_icons[i];
        JsonValue *obj = json_new_object();
        if (!obj) { json_free(arr_ti); json_free(root); return NULL; }
        bool tok = true;
        tok = tok && json_set_owned(obj, "Metric", json_new_number((double)ti->metric));
        tok = tok && json_set_owned(obj, "TargetMonitorId", json_new_string(ti->target_monitor_id));
        tok = tok && json_set_owned(obj, "TextColor", json_new_number((double)ti->text_color));
        tok = tok && json_set_owned(obj, "FontName", json_new_string(ti->font_name));
        tok = tok && json_set_owned(obj, "HideWhenDisplayHidden", json_new_bool(ti->hide_when_display_hidden));
        tok = tok && json_set_owned(obj, "ClickAction", json_new_string(icon_click_action_to_str(ti->click_action)));
        tok = tok && json_set_owned(obj, "RightClickAction", json_new_string(icon_click_action_to_str(ti->right_click_action)));
        tok = tok && json_set_owned(obj, "ClickEffect", json_new_string(ti->click_effect));
        tok = tok && json_set_owned(obj, "RightClickEffect", json_new_string(ti->right_click_effect));
        if (!tok || !json_append_owned(arr_ti, obj)) {
            if (!tok) json_free(obj);
            json_free(arr_ti);
            json_free(root);
            return NULL;
        }
    }
    if (!json_set_owned(root, "TrayIcons", arr_ti)) { json_free(root); return NULL; }
    if (!ok) { json_free(root); return NULL; }

    JsonValue *arr_pa = json_new_array();
    if (!arr_pa) { json_free(root); return NULL; }
    for (int i = 0; i < settings->pause_app_count && i < MAX_PAUSE_APPS; i++) {
        if (!settings->pause_apps[i][0]) continue;
        if (!json_append_owned(arr_pa, json_new_string(settings->pause_apps[i]))) {
            json_free(arr_pa);
            json_free(root);
            return NULL;
        }
    }
    if (!json_set_owned(root, "PauseApps", arr_pa)) { json_free(root); return NULL; }

    JsonValue *arr_tf = json_new_array();
    if (!arr_tf) { json_free(root); return NULL; }
    for (int i = 0; i < settings->taskbar_filter_count && i < MAX_TASKBAR_FILTER_APPS; i++) {
        if (!settings->taskbar_filter_apps[i][0]) continue;
        if (!json_append_owned(arr_tf, json_new_string(settings->taskbar_filter_apps[i]))) {
            json_free(arr_tf);
            json_free(root);
            return NULL;
        }
    }
    if (!json_set_owned(root, "TaskbarFilterApps", arr_tf)) { json_free(root); return NULL; }

    ok = ok && json_set_owned(root, "ClickAction", json_new_string(click_action_to_str(settings->click_action)));
    ok = ok && json_set_owned(root, "RightClickAction", json_new_string(click_action_to_str(settings->right_click_action)));
    ok = ok && json_set_owned(root, "ClickEffect", json_new_string(settings->click_effect));
    ok = ok && json_set_owned(root, "RightClickEffect", json_new_string(settings->right_click_effect));
    ok = ok && json_set_owned(root, "LargeScreenDetectionMode",
                              json_new_string(settings->detection_mode == SCREEN_DETECTION_ANY ? "AnyMonitor" : "PrimaryOnly"));
    ok = ok && json_set_owned(root, "CheckForUpdates", json_new_bool(settings->check_for_updates));
    ok = ok && json_set_owned(root, "IncludePrereleases", json_new_bool(settings->include_prereleases));
    ok = ok && json_set_owned(root, "ShowUpdateNotification", json_new_bool(settings->show_update_notification));
    ok = ok && json_set_owned(root, "AutoInstallUpdates", json_new_bool(settings->auto_install_updates));
    ok = ok && json_set_owned(root, "ShowUpdateBadge", json_new_bool(settings->show_update_badge));

    const char *uf_str = "Day";
    switch (settings->update_frequency) {
        case UPDATE_FREQ_HOUR:  uf_str = "Hour"; break;
        case UPDATE_FREQ_WEEK:  uf_str = "Week"; break;
        case UPDATE_FREQ_MONTH: uf_str = "Month"; break;
        default:                uf_str = "Day"; break;
    }
    ok = ok && json_set_owned(root, "UpdateFrequency", json_new_string(uf_str));
    ok = ok && json_set_owned(root, "LastUpdateCheck", json_new_string(settings->last_update_check[0] ? settings->last_update_check : "0001-01-01T00:00:00"));
    ok = ok && json_set_owned(root, "SkippedVersion", json_new_string(settings->skipped_version));
    if (!ok) { json_free(root); return NULL; }

    /* CustomColorMatrices */
    JsonValue *arr_cm = json_new_array();
    if (!arr_cm) { json_free(root); return NULL; }
    for (int i = 0; i < settings->custom_matrix_count && i < MAX_CUSTOM_MATRICES; i++) {
        const CustomColorMatrix *cm = &settings->custom_matrices[i];
        if (!cm->name[0]) continue;
        JsonValue *obj = json_new_object();
        JsonValue *mat_arr = json_new_array();
        if (!obj || !mat_arr) {
            json_free(obj);
            json_free(mat_arr);
            json_free(arr_cm);
            json_free(root);
            return NULL;
        }
        for (int r = 0; r < 5; r++) {
            JsonValue *row_arr = json_new_array();
            if (!row_arr) {
                json_free(mat_arr);
                json_free(obj);
                json_free(arr_cm);
                json_free(root);
                return NULL;
            }
            for (int c = 0; c < 5; c++) {
                double v = (double)cm->matrix[r][c];
                if (!isfinite(v)) v = (r == c) ? 1.0 : 0.0;
                if (!json_append_owned(row_arr, json_new_number(v))) {
                    json_free(row_arr);
                    json_free(mat_arr);
                    json_free(obj);
                    json_free(arr_cm);
                    json_free(root);
                    return NULL;
                }
            }
            if (!json_append_owned(mat_arr, row_arr)) {
                json_free(mat_arr);
                json_free(obj);
                json_free(arr_cm);
                json_free(root);
                return NULL;
            }
        }
        if (!json_set_owned(obj, "Matrix", mat_arr) ||
            !json_set_owned(obj, "Name", json_new_string(cm->name))) {
            json_free(obj);
            json_free(arr_cm);
            json_free(root);
            return NULL;
        }
        if (!json_append_owned(arr_cm, obj)) {
            json_free(arr_cm);
            json_free(root);
            return NULL;
        }
    }
    if (!json_set_owned(root, "CustomColorMatrices", arr_cm)) { json_free(root); return NULL; }

    /* BrightnessShortcuts */
    JsonValue *arr_sc = json_new_array();
    if (!arr_sc) { json_free(root); return NULL; }
    for (int i = 0; i < settings->shortcut_count && i < MAX_SHORTCUT_RULES; i++) {
        const BrightnessShortcutRule *r = &settings->shortcuts[i];
        JsonValue *obj = json_new_object();
        if (!obj) { json_free(arr_sc); json_free(root); return NULL; }

        const char *feat_s = "Brightness";
        switch (r->feature) {
            case DDC_FEATURE_CONTRAST:     feat_s = "Contrast"; break;
            case DDC_FEATURE_VOLUME:       feat_s = "Volume"; break;
            case DDC_FEATURE_POWER_MODE:   feat_s = "PowerMode"; break;
            case DDC_FEATURE_INPUT_SOURCE: feat_s = "InputSource"; break;
            default:                       feat_s = "Brightness"; break;
        }
        const char *act_s = "Increase";
        if (r->action == SHORTCUT_DECREASE) act_s = "Decrease";
        else if (r->action == SHORTCUT_SET_TO) act_s = "SetTo";
        else if (r->action == SHORTCUT_TOGGLE) act_s = "Toggle";

        bool rok = json_set_owned(obj, "Id", json_new_string(r->id)) &&
                   json_set_owned(obj, "Accelerator", json_new_string(r->accelerator)) &&
                   json_set_owned(obj, "TargetMonitorId", json_new_string(r->target_monitor_id)) &&
                   json_set_owned(obj, "Feature", json_new_string(feat_s)) &&
                   json_set_owned(obj, "Action", json_new_string(act_s)) &&
                   json_set_owned(obj, "Value", json_new_number((double)r->value)) &&
                   json_set_owned(obj, "Unit", json_new_string(r->unit[0] ? r->unit : "%")) &&
                   json_set_owned(obj, "Modifiers", json_new_string(r->modifiers[0] ? r->modifiers : "Control")) &&
                   json_set_owned(obj, "Key", json_new_string(r->key[0] ? r->key : "None")) &&
                   json_set_owned(obj, "Enabled", json_new_bool(r->enabled));
        if (!rok) { json_free(obj); json_free(arr_sc); json_free(root); return NULL; }
        if (!json_append_owned(arr_sc, obj)) { json_free(arr_sc); json_free(root); return NULL; }
    }
    if (!json_set_owned(root, "BrightnessShortcuts", arr_sc)) { json_free(root); return NULL; }

    /* MonitorNicknames & KnownMonitors */
    JsonValue *obj_nicks = json_new_object();
    JsonValue *arr_km = json_new_array();
    if (!obj_nicks || !arr_km) {
        json_free(obj_nicks);
        json_free(arr_km);
        json_free(root);
        return NULL;
    }
    for (int i = 0; i < settings->known_monitor_count && i < MAX_KNOWN_MONITORS; i++) {
        const KnownMonitorEntry *m = &settings->known_monitors[i];
        if (!m->hardware_id[0]) continue;
        if (m->nickname[0] && !json_set_owned(obj_nicks, m->hardware_id, json_new_string(m->nickname))) {
            json_free(obj_nicks);
            json_free(arr_km);
            json_free(root);
            return NULL;
        }
        JsonValue *mo = json_new_object();
        if (!mo) {
            json_free(obj_nicks);
            json_free(arr_km);
            json_free(root);
            return NULL;
        }
        bool mok = json_set_owned(mo, "HardwareId", json_new_string(m->hardware_id)) &&
                   json_set_owned(mo, "LegacyHardwareId", json_new_string(m->legacy_id)) &&
                   json_set_owned(mo, "DeviceName", json_new_string(m->device_name)) &&
                   json_set_owned(mo, "SystemModelName", json_new_string(m->system_model_name)) &&
                   json_set_owned(mo, "Nickname", json_new_string(m->nickname)) &&
                   json_set_owned(mo, "IsInternal", json_new_bool(m->is_internal)) &&
                   json_set_owned(mo, "CustomDiagonalInches", json_new_number(m->custom_diagonal_inches)) &&
                   json_set_owned(mo, "MinBrightness", json_new_number((double)m->clamp_min)) &&
                   json_set_owned(mo, "MaxBrightness", json_new_number((double)m->clamp_max)) &&
                   json_set_owned(mo, "FirstSeen", json_new_string(m->first_seen)) &&
                   json_set_owned(mo, "LastSeen", json_new_string(m->last_seen)) &&
                   json_set_owned(mo, "DisplayName", json_new_string(m->nickname[0] ? m->nickname : m->system_model_name));
        if (!mok) {
            json_free(mo);
            json_free(obj_nicks);
            json_free(arr_km);
            json_free(root);
            return NULL;
        }
        if (!json_append_owned(arr_km, mo)) {
            json_free(obj_nicks);
            json_free(arr_km);
            json_free(root);
            return NULL;
        }
    }
    if (!json_set_owned(root, "MonitorNicknames", obj_nicks)) {
        json_free(arr_km);
        json_free(root);
        return NULL;
    }
    if (!json_set_owned(root, "KnownMonitors", arr_km)) { json_free(root); return NULL; }

    /* BrightnessSchedules */
    JsonValue *arr_sched = json_new_array();
    if (!arr_sched) { json_free(root); return NULL; }
    for (int i = 0; i < settings->schedule_count && i < MAX_SCHEDULE_RULES; i++) {
        const BrightnessScheduleRule *sr = &settings->schedules[i];
        JsonValue *so = json_new_object();
        if (!so) { json_free(arr_sched); json_free(root); return NULL; }
        const char *ea_s = "None";
        if (sr->effect_action == SCHED_EFFECT_OFF) ea_s = "Off";
        else if (sr->effect_action == SCHED_EFFECT_SET) ea_s = "Set";
        bool sok = json_set_owned(so, "Id", json_new_string(sr->id)) &&
                   json_set_owned(so, "Enabled", json_new_bool(sr->enabled)) &&
                   json_set_owned(so, "Hour", json_new_number((double)sr->hour)) &&
                   json_set_owned(so, "Minute", json_new_number((double)sr->minute)) &&
                   json_set_owned(so, "Brightness", json_new_number((double)sr->brightness)) &&
                   json_set_owned(so, "TargetMonitorId", json_new_string(sr->target_monitor_id[0] ? sr->target_monitor_id : "ALL")) &&
                   json_set_owned(so, "EffectAction", json_new_string(ea_s)) &&
                   json_set_owned(so, "EffectName", json_new_string(sr->effect_name));
        if (!sok) { json_free(so); json_free(arr_sched); json_free(root); return NULL; }
        if (!json_append_owned(arr_sched, so)) { json_free(arr_sched); json_free(root); return NULL; }
    }
    if (!json_set_owned(root, "BrightnessSchedules", arr_sched)) { json_free(root); return NULL; }

    if (!json_set_owned(root, "UsePointsForBrightness", json_new_bool(settings->use_points_for_brightness)) ||
        !json_set_owned(root, "LinkBrightness", json_new_bool(settings->link_brightness)) ||
        !json_set_owned(root, "ScaleClampedBrightness", json_new_bool(settings->scale_clamped_brightness)) ||
        !json_set_owned(root, "IdleDimEnabled", json_new_bool(settings->idle_dim_enabled)) ||
        !json_set_owned(root, "IdleDimTimeoutSec", json_new_number((double)settings->idle_dim_timeout_sec)) ||
        !json_set_owned(root, "IdleDimLevel", json_new_number((double)settings->idle_dim_level)) ||
        !json_set_owned(root, "SchedulesEnabled", json_new_bool(settings->schedules_enabled))) {
        json_free(root);
        return NULL;
    }
    return root;
}

static bool write_json_atomic(const wchar_t *dest_path, const char *out_json) {
    if (!dest_path || !*dest_path || !out_json) return false;
    bool write_success = false;
    wchar_t tmp_path[MAX_PATH] = L"";
    const wchar_t *slash = wcsrchr(dest_path, L'\\');
    if (slash && (size_t)(slash - dest_path) < MAX_PATH - 15) {
        wchar_t dir[MAX_PATH];
        size_t dlen = (size_t)(slash - dest_path);
        if (dlen == 0) {
            dir[0] = L'\\';
            dir[1] = L'\0';
        } else if (dlen == 2 && dest_path[1] == L':') {
            dir[0] = dest_path[0];
            dir[1] = L':';
            dir[2] = L'\\';
            dir[3] = L'\0';
        } else {
            memcpy(dir, dest_path, dlen * sizeof(wchar_t));
            dir[dlen] = L'\0';
        }
        if (GetTempFileNameW(dir, L"stb", 0, tmp_path) == 0) {
            tmp_path[0] = L'\0';
        }
    }
    if (!tmp_path[0]) {
        LONG seq = InterlockedIncrement(&g_tmpFileSeq);
        int n = _snwprintf(tmp_path, MAX_PATH, L"%ls.%lx.tmp",
                           dest_path, (unsigned long)(GetCurrentProcessId() ^ (DWORD)seq));
        if (n < 0 || n >= MAX_PATH) return false;
    }

    HANDLE hOut = CreateFileW(tmp_path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hOut != INVALID_HANDLE_VALUE) {
        DWORD len = (DWORD)strlen(out_json);
        DWORD written = 0;
        if (WriteFile(hOut, out_json, len, &written, NULL) && written == len) {
            FlushFileBuffers(hOut);
            write_success = true;
        }
        CloseHandle(hOut);
    }

    if (write_success) {
        bool moved = false;
        for (int attempt = 0; attempt < 10; attempt++) {
            if (MoveFileExW(tmp_path, dest_path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                moved = true;
                break;
            }
            Sleep((DWORD)(5 * (attempt + 1)));
        }
        if (!moved) {
            write_success = false;
            DeleteFileW(tmp_path);
        }
    } else {
        DeleteFileW(tmp_path);
    }
    return write_success;
}

static bool read_file_capped(HANDLE hFile, size_t max_bytes, char **out_buf, size_t *out_len) {
    LARGE_INTEGER liSize;
    if (!GetFileSizeEx(hFile, &liSize) || liSize.QuadPart <= 0 || liSize.QuadPart > (LONGLONG)max_bytes) {
        return false;
    }
    size_t sz = (size_t)liSize.QuadPart;
    char *buf = (char *)malloc(sz + 1);
    if (!buf) return false;
    size_t total = 0;
    while (total < sz) {
        DWORD rd = 0;
        if (!ReadFile(hFile, buf + total, (DWORD)(sz - total), &rd, NULL)) {
            free(buf);
            return false;
        }
        if (rd == 0) break;
        total += (size_t)rd;
    }
    if (total == 0) {
        free(buf);
        return false;
    }
    buf[total] = '\0';
    *out_buf = buf;
    if (out_len) *out_len = total;
    return true;
}

static HANDLE acquire_settings_file_mutex(void) {
    HANDLE hMutex = CreateMutexW(NULL, FALSE, SETTINGS_FILE_MUTEX_NAME);
    if (!hMutex && GetLastError() == ERROR_ACCESS_DENIED) {
        hMutex = OpenMutexW(SYNCHRONIZE | MUTEX_MODIFY_STATE, FALSE, SETTINGS_FILE_MUTEX_NAME);
    }
    return hMutex;
}

bool settings_load(AppSettings *settings) {
    if (!settings) return false;
    settings_get_default(settings);

    wchar_t path[MAX_PATH];
    if (!settings_get_path(path, MAX_PATH)) return false;

    HANDLE hMutex = acquire_settings_file_mutex();
    if (!hMutex) return false;
    DWORD wr = WaitForSingleObject(hMutex, 2000);
    if (wr != WAIT_OBJECT_0 && wr != WAIT_ABANDONED) {
        CloseHandle(hMutex);
        return false;
    }

    HANDLE hFile = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) {
        ReleaseMutex(hMutex);
        CloseHandle(hMutex);
        return false;
    }

    char *buf = NULL;
    bool read_ok = read_file_capped(hFile, 2 * 1024 * 1024, &buf, NULL);
    CloseHandle(hFile);
    ReleaseMutex(hMutex);
    CloseHandle(hMutex);

    if (!read_ok || !buf) {
        free(buf);
        return false;
    }

    JsonValue *root = json_parse(buf);
    free(buf);
    if (!root || root->type != JSON_OBJECT) {
        json_free(root);
        return false;
    }

    bool ok = settings_parse_json(root, settings, false);
    json_free(root);
    return ok;
}

bool settings_save(const AppSettings *settings) {
    if (!settings) return false;

    wchar_t path[MAX_PATH];
    if (!settings_get_path(path, MAX_PATH)) return false;

    HANDLE hMutex = acquire_settings_file_mutex();
    if (!hMutex) return false;
    DWORD wr = WaitForSingleObject(hMutex, 2000);
    if (wr != WAIT_OBJECT_0 && wr != WAIT_ABANDONED) {
        CloseHandle(hMutex);
        return false;
    }

    /* Read existing JSON if valid to preserve any unknown top-level keys */
    JsonValue *existing_root = NULL;
    HANDLE hFile = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile != INVALID_HANDLE_VALUE) {
        char *existing = NULL;
        if (read_file_capped(hFile, 2 * 1024 * 1024, &existing, NULL) && existing) {
            existing_root = json_parse(existing);
            free(existing);
        }
        CloseHandle(hFile);
    }

    JsonValue *root = settings_build_json(settings, existing_root);
    if (!root) {
        ReleaseMutex(hMutex);
        CloseHandle(hMutex);
        return false;
    }

    char *out_json = json_serialize(root, true);
    json_free(root);

    bool write_success = false;
    if (out_json) {
        write_success = write_json_atomic(path, out_json);
        free(out_json);
    }

    ReleaseMutex(hMutex);
    CloseHandle(hMutex);

    if (write_success) {
        settings_signal_ui_reload();
    }
    return write_success;
}

bool settings_export_to_file(const AppSettings *settings, const wchar_t *dest_path) {
    if (!settings || !dest_path || !*dest_path) return false;

    JsonValue *root = settings_build_json(settings, NULL);
    if (!root) return false;

    char *out_json = json_serialize(root, true);
    json_free(root);
    if (!out_json) return false;

    bool ok = write_json_atomic(dest_path, out_json);
    free(out_json);
    return ok;
}

bool settings_import_from_file(const wchar_t *src_path, AppSettings *out_settings, char *err_buf, size_t err_max) {
    if (err_buf && err_max > 0) err_buf[0] = '\0';
    if (!src_path || !*src_path || !out_settings) {
        safe_copy_str(err_buf, err_max, "Invalid arguments.");
        return false;
    }

    HANDLE hFile = CreateFileW(src_path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) {
        safe_copy_str(err_buf, err_max, "Could not open the selected file.");
        return false;
    }

    LARGE_INTEGER liSize;
    if (!GetFileSizeEx(hFile, &liSize) || liSize.QuadPart <= 0) {
        CloseHandle(hFile);
        safe_copy_str(err_buf, err_max, "The selected file is empty.");
        return false;
    }
    if (liSize.QuadPart > 2 * 1024 * 1024) {
        CloseHandle(hFile);
        safe_copy_str(err_buf, err_max, "The selected file is too large (max 2 MB).");
        return false;
    }

    char *buf = NULL;
    bool read_ok = read_file_capped(hFile, 2 * 1024 * 1024, &buf, NULL);
    CloseHandle(hFile);

    if (!read_ok || !buf) {
        free(buf);
        safe_copy_str(err_buf, err_max, "Failed to read file contents.");
        return false;
    }

    JsonValue *root = json_parse(buf);
    free(buf);
    if (!root || root->type != JSON_OBJECT) {
        json_free(root);
        safe_copy_str(err_buf, err_max, "The selected file is not valid JSON.");
        return false;
    }

    AppSettings *parsed = (AppSettings *)malloc(sizeof(AppSettings));
    if (!parsed) {
        json_free(root);
        safe_copy_str(err_buf, err_max, "Out of memory parsing preferences.");
        return false;
    }
    if (!settings_parse_json(root, parsed, true)) {
        free(parsed);
        json_free(root);
        safe_copy_str(err_buf, err_max, "The selected JSON does not contain recognized SmartTaskbar++ preferences.");
        return false;
    }
    json_free(root);

    *out_settings = *parsed;
    free(parsed);
    return true;
}

void settings_signal_ui_reload(void) {
    HANDLE hEvent = OpenEventW(EVENT_MODIFY_STATE, FALSE, SETTINGS_UI_RELOAD_EVENT_NAME);
    if (hEvent) {
        SetEvent(hEvent);
        CloseHandle(hEvent);
    }
}

void settings_signal_daemon_reload(void) {
    HANDLE hEvent = OpenEventW(EVENT_MODIFY_STATE, FALSE, SETTINGS_RELOAD_EVENT_NAME);
    if (hEvent) {
        SetEvent(hEvent);
        CloseHandle(hEvent);
    }
}

void settings_signal_reload(void) {
    settings_signal_daemon_reload();
    settings_signal_ui_reload();
}

static bool get_startup_lnk_path(wchar_t *out_path, size_t max_len) {
    wchar_t startup_dir[MAX_PATH];
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_STARTUP, NULL, 0, startup_dir))) {
        int n = swprintf(out_path, max_len, L"%ls\\SmartTaskbar++.lnk", startup_dir);
        return (n > 0 && (size_t)n < max_len);
    }
    return false;
}

bool startup_is_enabled(void) {
    wchar_t lnk[MAX_PATH];
    if (!get_startup_lnk_path(lnk, MAX_PATH)) return false;
    DWORD attrs = GetFileAttributesW(lnk);
    return (attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY));
}

bool startup_set(bool enable) {
    wchar_t lnk[MAX_PATH];
    if (!get_startup_lnk_path(lnk, MAX_PATH)) return false;

    if (!enable) {
        if (GetFileAttributesW(lnk) != INVALID_FILE_ATTRIBUTES) {
            return DeleteFileW(lnk) != FALSE;
        }
        return true;
    }

    wchar_t exe_path[MAX_PATH];
    DWORD exe_len = GetModuleFileNameW(NULL, exe_path, MAX_PATH);
    if (exe_len == 0 || exe_len >= MAX_PATH) return false;

    wchar_t work_dir[MAX_PATH];
    wcsncpy(work_dir, exe_path, MAX_PATH - 1);
    work_dir[MAX_PATH - 1] = L'\0';
    wchar_t *slash = wcsrchr(work_dir, L'\\');
    if (slash) *slash = L'\0';

    HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    bool need_uninit = (hr == S_OK || hr == S_FALSE);
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) {
        return false;
    }

    bool ok = false;
    IShellLinkW *psl = NULL;
    hr = CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&psl);
    if (SUCCEEDED(hr) && psl) {
        IShellLinkW_SetPath(psl, exe_path);
        IShellLinkW_SetWorkingDirectory(psl, work_dir);
        IShellLinkW_SetArguments(psl, L"--startup");
        IShellLinkW_SetDescription(psl, L"SmartTaskbar++");

        IPersistFile *ppf = NULL;
        hr = IShellLinkW_QueryInterface(psl, &IID_IPersistFile, (void **)&ppf);
        if (SUCCEEDED(hr) && ppf) {
            hr = IPersistFile_Save(ppf, lnk, TRUE);
            ok = SUCCEEDED(hr);
            IPersistFile_Release(ppf);
        }
        IShellLinkW_Release(psl);
    }

    if (need_uninit) CoUninitialize();
    return ok;
}
