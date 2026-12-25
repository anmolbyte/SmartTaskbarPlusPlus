#pragma once

#include <windows.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef APP_VER_MAJ
#define _STPP_STR2(x) #x
#define _STPP_STR(x) _STPP_STR2(x)
#define _STPP_WSTR2(x) L##x
#define _STPP_WSTR(x) _STPP_WSTR2(x)
#define APP_VERSION_A _STPP_STR(APP_VER_MAJ) "." _STPP_STR(APP_VER_MIN) "." _STPP_STR(APP_VER_PAT)
#define APP_VERSION_W _STPP_WSTR(_STPP_STR(APP_VER_MAJ)) L"." _STPP_WSTR(_STPP_STR(APP_VER_MIN)) L"." _STPP_WSTR(_STPP_STR(APP_VER_PAT))
#else
#define APP_VERSION_A "2.3.7"
#define APP_VERSION_W L"2.3.7"
#endif

#define SETTINGS_FILE_MUTEX_NAME      L"SmartTaskbar_Settings_File_Mutex"
#define SETTINGS_RELOAD_EVENT_NAME    L"SmartTaskbar_ReloadSettings"
#define SETTINGS_UI_RELOAD_EVENT_NAME L"SmartTaskbar_UIReloadSettings"
#define DAEMON_MUTEX_NAME             L"SmartTaskbar_Daemon_Mutex"
#define SETTINGS_APP_MUTEX_NAME       L"SmartTaskbar_Settings_Mutex"

#define MAX_SHORTCUT_RULES 64
#define MAX_KNOWN_MONITORS 32
#define MAX_CUSTOM_MATRICES 16
#define MAX_SCHEDULE_RULES 16
#define MAX_PAUSE_APPS 32
#define MAX_TASKBAR_FILTER_APPS 32
#define MAX_SOLAR_SCHEDULE_RULES 16
#define MAX_TRAY_ICONS 16

typedef enum {
    AUTO_MODE_NONE = 0,
    AUTO_MODE_AUTO = 1
} AutoModeType;

typedef enum {
    CLICK_ACTION_TOGGLE_INVERSION = 0,
    CLICK_ACTION_TOGGLE_AUTO_MODE = 1,
    CLICK_ACTION_SET_SHOW_MODE = 2,
    CLICK_ACTION_SET_HIDE_MODE = 3,
    CLICK_ACTION_NONE = 4,
    CLICK_ACTION_OPEN_MENU = 5
} TrayClickAction;

typedef enum {
    SCREEN_DETECTION_PRIMARY = 0,
    SCREEN_DETECTION_ANY = 1
} LargeScreenDetectionMode;

typedef enum {
    UPDATE_FREQ_HOUR = 0,
    UPDATE_FREQ_DAY = 1,
    UPDATE_FREQ_WEEK = 2,
    UPDATE_FREQ_MONTH = 3
} UpdateFrequency;

typedef enum {
    DDC_FEATURE_BRIGHTNESS   = 0,
    DDC_FEATURE_CONTRAST     = 1,
    DDC_FEATURE_VOLUME       = 2,
    DDC_FEATURE_POWER_MODE   = 3,
    DDC_FEATURE_INPUT_SOURCE = 4
} DdcFeatureType;

typedef enum {
    SCHED_EFFECT_NONE = 0,
    SCHED_EFFECT_OFF  = 1,
    SCHED_EFFECT_SET  = 2
} ScheduleEffectAction;

typedef struct {
    char id[64];
    bool enabled;
    int hour;                    /* 0..23 */
    int minute;                  /* 0..59 */
    int brightness;              /* 0..100 */
    char target_monitor_id[128]; /* "ALL" or hardware_id */
    ScheduleEffectAction effect_action;
    char effect_name[64];
} BrightnessScheduleRule;

typedef struct {
    char id[64];
    bool enabled;
    int hour;                    /* 0..23 */
    int minute;                  /* 0..59 */
    int kelvin;                  /* 1900..6500 */
} SolarScheduleRule;

typedef enum {
    TRAY_METRIC_ICON       = 0,
    TRAY_METRIC_BRIGHTNESS = 1,
    TRAY_METRIC_CONTRAST   = 2,
    TRAY_METRIC_VOLUME     = 3,
    TRAY_METRIC_KELVIN     = 4
} TrayIconMetric;

#define TRAY_CLICK_USE_GLOBAL (-1)

typedef struct {
    TrayIconMetric metric;
    char target_monitor_id[128]; /* "PRIMARY", "ALL", or hardware_id */
    DWORD text_color;            /* COLORREF RGB(r,g,b) */
    char font_name[32];          /* e.g. "Segoe UI" */
    bool hide_when_display_hidden;
    int click_action;            /* TRAY_CLICK_USE_GLOBAL (-1) or TrayClickAction */
    int right_click_action;      /* TRAY_CLICK_USE_GLOBAL (-1) or TrayClickAction */
    char click_effect[64];       /* "" = last activated, else effect/custom matrix name */
    char right_click_effect[64]; /* "" = last activated, else effect/custom matrix name */
} TrayIconConfig;

typedef enum {
    SHORTCUT_INCREASE = 0,
    SHORTCUT_DECREASE = 1,
    SHORTCUT_SET_TO = 2,
    SHORTCUT_TOGGLE = 3
} ShortcutAction;

typedef struct {
    char id[64];
    char accelerator[128];
    char target_monitor_id[128];
    DdcFeatureType feature;
    ShortcutAction action;
    int value;
    char unit[16];
    char modifiers[64];
    char key[64];
    bool enabled;
    bool is_registered; /* Runtime only */
    bool is_valid;      /* Runtime only */
} BrightnessShortcutRule;

typedef struct {
    char name[64];
    float matrix[5][5];
} CustomColorMatrix;

typedef struct {
    char hardware_id[128];
    char legacy_id[128];
    char device_name[256];
    char system_model_name[128];
    char nickname[64];
    bool is_internal;
    double custom_diagonal_inches; /* <= 0 means use auto-detected EDID/Windows size */
    int clamp_min;                 /* 0..100 */
    int clamp_max;                 /* 0..100 */
    char first_seen[64];
    char last_seen[64];
    char display_name[128];
} KnownMonitorEntry;

typedef struct {
    AutoModeType auto_mode;
    bool show_taskbar_when_exit;
    bool hide_taskbar_when_fullscreen;
    bool per_monitor_autohide;
    int taskbar_filter_mode;      /* 0 = Off, 1 = Blacklist (ignore), 2 = Whitelist (only react) */
    char taskbar_filter_apps[MAX_TASKBAR_FILTER_APPS][64];
    int taskbar_filter_count;
    bool start_on_login;
    double large_screen_threshold;
    bool disable_large_screen_override;
    bool is_negative_enabled;
    char active_color_effect[64];
    bool color_temp_enabled;
    int color_temp_kelvin;        /* 1900..6500, default 6500 */
    bool smooth_transitions;      /* Animate color effect / temp changes */
    int smooth_transition_ms;     /* Transition duration in ms (100..3000) */

    char pause_apps[MAX_PAUSE_APPS][64];
    int pause_app_count;

    bool solar_enabled;
    double solar_latitude;        /* -90..90 */
    double solar_longitude;       /* -180..180 */
    int solar_day_brightness;     /* 0..100 */
    int solar_night_brightness;   /* 0..100 */
    int solar_day_kelvin;         /* 1900..6500 */
    int solar_night_kelvin;       /* 1900..6500 */
    int solar_transition_min;     /* 0..180 */
    bool solar_control_brightness;
    bool solar_control_kelvin;

    bool solar_schedules_enabled;
    SolarScheduleRule solar_schedules[MAX_SOLAR_SCHEDULE_RULES];
    int solar_schedule_count;

    TrayIconConfig tray_icons[MAX_TRAY_ICONS];
    int tray_icon_count;

    TrayClickAction click_action;
    TrayClickAction right_click_action;
    char click_effect[64];       /* "" = last activated, else effect/custom matrix name */
    char right_click_effect[64]; /* "" = last activated, else effect/custom matrix name */
    LargeScreenDetectionMode detection_mode;
    bool check_for_updates;
    bool include_prereleases;
    bool show_update_notification;
    bool auto_install_updates;
    bool show_update_badge;
    UpdateFrequency update_frequency;
    char last_update_check[64];
    char skipped_version[32];
    bool use_points_for_brightness;
    bool link_brightness;
    bool scale_clamped_brightness;

    bool idle_dim_enabled;
    int idle_dim_timeout_sec;
    int idle_dim_level;

    bool schedules_enabled;
    BrightnessScheduleRule schedules[MAX_SCHEDULE_RULES];
    int schedule_count;

    BrightnessShortcutRule shortcuts[MAX_SHORTCUT_RULES];
    int shortcut_count;

    KnownMonitorEntry known_monitors[MAX_KNOWN_MONITORS];
    int known_monitor_count;

    CustomColorMatrix custom_matrices[MAX_CUSTOM_MATRICES];
    int custom_matrix_count;
} AppSettings;

void settings_lock(void);
void settings_unlock(void);

void settings_get_default(AppSettings *settings);
bool settings_get_path(wchar_t *out_path, size_t max_len);
bool settings_load(AppSettings *settings);
bool settings_save(const AppSettings *settings);
AppSettings *settings_alloc_copy(const AppSettings *src);
bool settings_save_locked(const AppSettings *live_settings);
bool settings_export_to_file(const AppSettings *settings, const wchar_t *dest_path);
bool settings_import_from_file(const wchar_t *src_path, AppSettings *out_settings, char *err_buf, size_t err_max);
void settings_signal_reload(void);
void settings_signal_ui_reload(void);
void settings_signal_daemon_reload(void);

void settings_generate_guid(char *out_buf, size_t max_len);
void settings_format_now_utc_iso(char *out_buf, size_t max_len);
bool settings_parse_iso_to_systemtime_local(const char *iso, SYSTEMTIME *out_local);
bool settings_parse_iso_to_filetime_utc(const char *iso, FILETIME *out_ft);

void utf8_to_wide(const char *src, wchar_t *dst, size_t dst_chars);
void wide_to_utf8(const wchar_t *src, char *dst, size_t dst_bytes);
void settings_copy_str(char *dst, size_t max_len, const char *src);

bool startup_set(bool enable);
bool startup_is_enabled(void);
