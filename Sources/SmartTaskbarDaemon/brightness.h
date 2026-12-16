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
    bool supports_brightness;     /* true for WMI internal or DXVA2 monitors */
    bool has_physical_handle;     /* true if physical_handle was acquired (0 can be a valid DXVA2 handle) */
    bool use_high_level_bri;      /* true if GetMonitorBrightness was needed instead of VCP 0x10 */
    HANDLE physical_handle;
    int current_brightness;       /* 0 to 100 */
    int min_brightness;
    int max_brightness;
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
    double auto_diagonal_inches;   /* 0.0 if unknown or offline */
    double custom_diagonal_inches; /* <= 0.0 means use auto-detected size */
    char last_seen[64];
} KnownMonitorView;

void brightness_init(HWND main_hwnd, AppSettings *settings);
void brightness_cleanup(void);
void brightness_refresh_monitors(void);
int brightness_get_count(void);
bool brightness_get_info(int index, MonitorInfo *out_info);
void brightness_set_direct(int index, int brightness);
bool brightness_set_by_hardware_id(const char *hardware_id, int brightness);
void brightness_adjust(const char *target_id, int action, int value);
void brightness_adjust_feature(const char *target_id, int feature, int action, int value);

int ddc_scale_from_raw(DWORD raw_cur, DWORD raw_max);
DWORD ddc_scale_to_raw(int pct, DWORD raw_max);
int ddc_compute_next_value(int current_val, int action, int value, int min_val, int max_val);

int brightness_get_known_monitors(KnownMonitorView *out_list, int max_count);
bool brightness_set_nickname(const char *hardware_id, const wchar_t *nickname);
bool brightness_set_custom_diagonal(const char *hardware_id, double custom_inches);
bool brightness_forget_monitor(const char *hardware_id);
bool brightness_match_known_monitor(const char *km_hw_id, const char *km_legacy_id, bool km_internal,
                                    const char *m_hw_id, const char *m_legacy_id, bool m_internal);
double brightness_find_custom_diagonal_for_ids(const AppSettings *settings,
                                             const char *hw_id, const char *legacy_id, const char *edid_model);
double brightness_get_custom_diagonal_for_device(const wchar_t *display_device);
