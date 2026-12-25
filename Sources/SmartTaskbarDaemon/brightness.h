#pragma once

#include <windows.h>
#include <stdbool.h>
#include "settings.h"

#define MAX_APP_MONITORS 16

typedef struct {
    char hardware_id[128];
    char legacy_id[128];
    wchar_t device_name[256];     /* e.g. \\.\DISPLAY1 or WMI instance */
    wchar_t desktop_device[64];   /* Desktop display adapter e.g. \\.\DISPLAY1 */
    wchar_t model_name[128];      /* e.g. DELL U2718Q */
    wchar_t display_name[128];    /* Nickname or model_name */
    wchar_t nickname[64];
    bool is_internal;
    bool is_primary;              /* true if MONITORINFOF_PRIMARY is set */
    bool supports_brightness;     /* true for WMI internal or verified DXVA2 monitors */
    bool has_physical_handle;     /* true if physical_handle was acquired (0 can be a valid DXVA2 handle) */
    bool use_high_level_bri;      /* true if GetMonitorBrightness was needed instead of VCP 0x10 */
    HANDLE physical_handle;
    int current_brightness;       /* 0 to 100 */
    int current_contrast;         /* 0 to 100, -1 if unavailable */
    int current_volume;           /* 0 to 100, -1 if unavailable */
    int min_brightness;
    int max_brightness;
    int clamp_min;                /* User-configured min % (0..100) */
    int clamp_max;                /* User-configured max % (0..100) */
    int physical_index;
    double auto_diagonal_inches;  /* Raw EDID / GDI diagonal when measured */
    wchar_t wmi_instance_name[256];
} MonitorInfo;

typedef struct {
    char hardware_id[128];
    char legacy_id[128];
    wchar_t device_name[256];
    wchar_t system_model_name[128];
    wchar_t nickname[64];
    wchar_t display_name[128];
    bool is_internal;
    bool is_connected;
    bool supports_brightness;
    int current_brightness;
    int clamp_min;
    int clamp_max;
    double auto_diagonal_inches;   /* 0.0 if unknown or offline */
    double custom_diagonal_inches; /* <= 0.0 means use auto-detected size */
    char last_seen[64];
} KnownMonitorView;

void brightness_init(HWND main_hwnd, AppSettings *settings);
void brightness_cleanup(void);
void brightness_refresh_monitors(void);
bool brightness_needs_retry(void);
int brightness_get_count(void);
bool brightness_get_info(int index, MonitorInfo *out_info);
void brightness_set_direct(int index, int brightness);
bool brightness_set_by_hardware_id(const char *hardware_id, int brightness);
void brightness_adjust(const char *target_id, int action, int value);
void brightness_adjust_feature(const char *target_id, int feature, int action, int value);

int brightness_clamp_hw(int val, int clamp_min, int clamp_max);
int brightness_hw_to_ui(int hw_val, int clamp_min, int clamp_max, bool scale_mode);
int brightness_ui_to_hw(int ui_val, int clamp_min, int clamp_max, bool scale_mode);
bool brightness_set_clamp_bounds(const char *hardware_id, int clamp_min, int clamp_max);

bool brightness_is_idle_dimmed(void);
void brightness_idle_dim(int dim_level);
void brightness_idle_restore(void);
void brightness_apply_schedule_target(const char *target_id, int brightness_pct);
int brightness_collect_matching_schedules(const AppSettings *settings,
                                          int prev_year, int prev_month, int prev_day, int prev_min,
                                          int cur_year, int cur_month, int cur_day, int cur_min,
                                          int *out_indices, int max_out);

bool solar_calc_sunrise_sunset(int year, int month, int day,
                               double lat_deg, double lon_deg,
                               int tz_offset_min,
                               int *out_sunrise_min, int *out_sunset_min);
double solar_compute_night_factor(int cur_min, int sunrise_min, int sunset_min, int transition_min);

int ddc_scale_from_raw(DWORD raw_cur, DWORD raw_max);
DWORD ddc_scale_to_raw(int pct, DWORD raw_max);
int ddc_compute_next_value(int current_val, int action, int value, int min_val, int max_val);

int brightness_get_known_monitors(KnownMonitorView *out_list, int max_count);
bool brightness_set_nickname(const char *hardware_id, const wchar_t *nickname);
bool brightness_set_custom_diagonal(const char *hardware_id, double custom_inches);
bool brightness_forget_monitor(const char *hardware_id);
bool brightness_match_known_monitor(const char *km_hw_id, const char *km_legacy_id, bool km_internal,
                                    const char *m_hw_id, const char *m_legacy_id, bool m_internal);
int brightness_find_known_monitor_match(const KnownMonitorEntry *known, int known_count,
                                        const bool *used,
                                        const char *m_hw_id, const char *m_legacy_id, bool m_internal);
bool brightness_resolve_monitor_id(const char *target_id, char *out_live_id, size_t out_max);
bool brightness_monitor_target_available(const char *target_id);
bool brightness_parse_edid_serial(const BYTE *edid, DWORD edid_size, char *out_serial, size_t max_len);
bool brightness_format_serial_monitor_id(const char *edid_model, const char *edid_serial,
                                         char *out_id, size_t out_max);
int brightness_find_live_monitor_by_model(const MonitorInfo *live, int live_count, const char *target_id);
bool brightness_should_prune_monitor(const KnownMonitorEntry *km, bool used, const AppSettings *settings);
double brightness_find_custom_diagonal_for_ids(const AppSettings *settings,
                                             const char *hw_id, const char *legacy_id, const char *edid_model);
double brightness_get_custom_diagonal_for_device(const wchar_t *display_device);
