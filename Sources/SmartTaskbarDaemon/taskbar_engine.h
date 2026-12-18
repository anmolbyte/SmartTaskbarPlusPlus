#pragma once

#include <windows.h>
#include <stdbool.h>
#include "settings.h"

#define MAX_TASKBARS 16

typedef enum {
    TASKBAR_POS_BOTTOM = 0,
    TASKBAR_POS_TOP = 1,
    TASKBAR_POS_LEFT = 2,
    TASKBAR_POS_RIGHT = 3
} TaskbarPosition;

typedef struct {
    HWND handle;
    RECT rect;
    bool is_show;
    bool is_primary;
    TaskbarPosition position;
    HMONITOR monitor;
} TaskbarInfo;

typedef enum {
    TASKBAR_BEHAVIOR_DO_NOTHING = 0,
    TASKBAR_BEHAVIOR_PENDING = 1,
    TASKBAR_BEHAVIOR_SHOW = 2,
    TASKBAR_BEHAVIOR_HIDE = 3
} TaskbarBehavior;

typedef struct {
    HMONITOR show_monitor;
    bool send_show;
    bool send_hide;
} TaskbarMultiAction;

typedef enum {
    WIN11_APPBAR_NONE = 0,
    WIN11_APPBAR_SHOW_ALL = 1,
    WIN11_APPBAR_AUTOHIDE = 2
} Win11AppBarAction;

typedef struct {
    bool valid;
    int last_kind;
    HMONITOR last_monitor;
    unsigned int want_mask;
    int tb_count;
    ULONGLONG last_send_tick;
    int attempts;
    bool saw_settled;
} TaskbarDispatchLatch;

void taskbar_engine_init(HWND hwnd_main);
void taskbar_engine_tick(const AppSettings *settings);
void taskbar_engine_stop(const AppSettings *settings);
void taskbar_engine_restore(bool show_taskbar);
void taskbar_engine_invalidate_cache(void);
void taskbar_engine_on_shell_event(void);
bool taskbar_engine_needs_fast_tick(void);
double taskbar_engine_measure_device_diagonal_inches(const wchar_t *display_device_name);
double taskbar_engine_get_detected_diagonal_inches(LargeScreenDetectionMode mode);
bool taskbar_is_foreground_fullscreen(void);

bool taskbar_compute_geometry(const RECT *raw_rect, const RECT *mon_bounds,
                              TaskbarPosition *out_pos, bool *out_is_show, RECT *out_rect);
TaskbarMultiAction taskbar_decide_multi_action(const TaskbarInfo *taskbars, const bool *want_show,
                                               const bool *mouse_hover, int count,
                                               HMONITOR preferred_monitor);
bool taskbar_should_dispatch_action(TaskbarDispatchLatch *latch, const TaskbarInfo *taskbars,
                                    const bool *want_show, const bool *mouse_hover,
                                    int count, const TaskbarMultiAction *act, ULONGLONG now);
Win11AppBarAction taskbar_decide_win11_appbar_action(const bool *want_show, const bool *mouse_hover,
                                                   int count, bool any_tb_fullscreen,
                                                   bool is_currently_autohide, bool grace_active);
bool taskbar_rect_or_zoom_obscures_taskbar(const TaskbarInfo *tb, const RECT *win_rect,
                                          HMONITOR win_mon, bool is_zoomed);
bool taskbar_window_passes_filter(const AppSettings *settings, const char *exe_name, const wchar_t *class_name);
