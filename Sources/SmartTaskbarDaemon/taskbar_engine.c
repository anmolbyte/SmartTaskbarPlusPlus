#include "taskbar_engine.h"
#include <math.h>
#include <string.h>
#include <stdlib.h>
#include <dwmapi.h>

#define TRAY_BAR_FLAG           0x05D1
#define TRAY_TOLERANCE          6
#define MAX_HANDLES             128
#define MAX_STACK               64
#define MAX_ENUM_WINDOWS        128

typedef HRESULT (WINAPI *pfnDwmGetWindowAttribute)(HWND, DWORD, PVOID, DWORD);
static pfnDwmGetWindowAttribute g_pfnDwmGetWindowAttribute = NULL;
static HMODULE g_hDwmapi = NULL;

typedef struct {
    HWND items[MAX_HANDLES];
    int count;
} HandleSet;

static void set_clear(HandleSet *set) {
    set->count = 0;
}

static bool set_contains(const HandleSet *set, HWND hwnd) {
    for (int i = 0; i < set->count; i++) {
        if (set->items[i] == hwnd) return true;
    }
    return false;
}

static void set_add(HandleSet *set, HWND hwnd) {
    if (set_contains(set, hwnd)) return;
    if (set->count < MAX_HANDLES) {
        set->items[set->count++] = hwnd;
    } else {
        memmove(&set->items[0], &set->items[1], sizeof(HWND) * (MAX_HANDLES - 1));
        set->items[MAX_HANDLES - 1] = hwnd;
    }
}

typedef struct {
    HWND items[MAX_STACK];
    int count;
} HandleStack;

static void stack_clear(HandleStack *st) {
    st->count = 0;
}

static bool stack_contains(const HandleStack *st, HWND hwnd) {
    for (int i = 0; i < st->count; i++) {
        if (st->items[i] == hwnd) return true;
    }
    return false;
}

static void stack_push(HandleStack *st, HWND hwnd) {
    if (stack_contains(st, hwnd)) return;
    if (st->count < MAX_STACK) {
        st->items[st->count++] = hwnd;
    }
}

static HWND stack_peek(const HandleStack *st) {
    if (st->count > 0) return st->items[st->count - 1];
    return NULL;
}

static HWND stack_pop(HandleStack *st) {
    if (st->count > 0) return st->items[--st->count];
    return NULL;
}

typedef struct {
    TaskbarInfo info;
    HandleStack hiding_windows;
    HWND last_fg;
} TaskbarState;

typedef struct {
    HMONITOR handle;
    RECT bounds;
} MonBounds;

typedef struct {
    HWND hwnd;
    RECT rect;
    HMONITOR monitor;
    bool is_zoomed;
} VisibleWinInfo;

/* Engine State */
static int g_timerCount = 0;
static TaskbarState g_taskbars[MAX_TASKBARS];
static int g_taskbarCount = 0;

static HandleSet g_nonMouseOverShowHandleSet;
static HandleSet g_nonDesktopShowHandleSet;
static HandleSet g_nonForegroundShowHandleSet;
static HandleSet g_desktopHandleSet;

static double g_cachedPrimaryDiagonal = 0.0;
static double g_cachedMaxDiagonal = 0.0;

void taskbar_engine_invalidate_cache(void) {
    g_cachedPrimaryDiagonal = 0.0;
    g_cachedMaxDiagonal = 0.0;
    set_clear(&g_nonMouseOverShowHandleSet);
    set_clear(&g_nonDesktopShowHandleSet);
    set_clear(&g_nonForegroundShowHandleSet);
    set_clear(&g_desktopHandleSet);
    for (int i = 0; i < MAX_TASKBARS; i++) {
        stack_clear(&g_taskbars[i].hiding_windows);
        g_taskbars[i].last_fg = NULL;
    }
}

void taskbar_engine_init(HWND hwnd_main) {
    (void)hwnd_main;
    memset(g_taskbars, 0, sizeof(g_taskbars));
    g_taskbarCount = 0;
    taskbar_engine_invalidate_cache();

    if (!g_hDwmapi) {
        g_hDwmapi = LoadLibraryW(L"dwmapi.dll");
        if (g_hDwmapi) {
            FARPROC proc = GetProcAddress(g_hDwmapi, "DwmGetWindowAttribute");
            memcpy(&g_pfnDwmGetWindowAttribute, &proc, sizeof(proc));
        }
    }
}

static HWND get_main_taskbar_handle(void) {
    return FindWindowW(L"Shell_TrayWnd", NULL);
}

static HMONITOR get_main_taskbar_monitor(void) {
    HWND h = get_main_taskbar_handle();
    return h ? MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST) : NULL;
}

static bool is_not_autohide(HWND hTaskbar) {
    APPBARDATA abd;
    memset(&abd, 0, sizeof(APPBARDATA));
    abd.cbSize = sizeof(APPBARDATA);
    abd.hWnd = hTaskbar;
    UINT state = (UINT)SHAppBarMessage(ABM_GETSTATE, &abd);
    return (state & ABS_AUTOHIDE) == 0;
}

static void set_autohide(HWND hTaskbar) {
    if (!is_not_autohide(hTaskbar)) return;
    APPBARDATA abd;
    memset(&abd, 0, sizeof(APPBARDATA));
    abd.cbSize = sizeof(APPBARDATA);
    abd.hWnd = hTaskbar;
    abd.lParam = ABS_AUTOHIDE;
    SHAppBarMessage(ABM_SETSTATE, &abd);
}

static void cancel_autohide(HWND hTaskbar) {
    if (is_not_autohide(hTaskbar)) return;
    APPBARDATA abd;
    memset(&abd, 0, sizeof(APPBARDATA));
    abd.cbSize = sizeof(APPBARDATA);
    abd.hWnd = hTaskbar;
    abd.lParam = ABS_ALWAYSONTOP;
    SHAppBarMessage(ABM_SETSTATE, &abd);
}

static bool compute_geometry_scored(const RECT *raw_rect, const RECT *mon_bounds,
                                    TaskbarPosition *out_pos, bool *out_is_show,
                                    RECT *out_rect, int *out_inward) {
    if (!raw_rect || !mon_bounds || !out_pos || !out_is_show || !out_rect) return false;

    int monWidth = mon_bounds->right - mon_bounds->left;
    int monHeight = mon_bounds->bottom - mon_bounds->top;
    int tbWidth = raw_rect->right - raw_rect->left;
    int tbHeight = raw_rect->bottom - raw_rect->top;
    if (monWidth <= 0 || monHeight <= 0 || tbWidth <= 0 || tbHeight <= 0) return false;

    if (tbWidth >= tbHeight && abs(tbWidth - monWidth) <= 4 && abs(raw_rect->left - mon_bounds->left) <= 4) {
        if (abs(raw_rect->bottom - mon_bounds->bottom) <= 2 && raw_rect->top >= mon_bounds->top - 2) {
            *out_rect = *raw_rect;
            *out_is_show = true;
            *out_pos = TASKBAR_POS_BOTTOM;
            if (out_inward) *out_inward = tbHeight;
            return true;
        }
        if (abs(raw_rect->top - mon_bounds->top) <= 2 && raw_rect->bottom <= mon_bounds->bottom + 2) {
            *out_rect = *raw_rect;
            *out_is_show = true;
            *out_pos = TASKBAR_POS_TOP;
            if (out_inward) *out_inward = tbHeight;
            return true;
        }
        if (raw_rect->bottom > mon_bounds->bottom &&
            raw_rect->top >= mon_bounds->bottom - tbHeight &&
            raw_rect->top <= mon_bounds->bottom + 2) {
            int delta = raw_rect->bottom - mon_bounds->bottom;
            out_rect->left = raw_rect->left;
            out_rect->top = raw_rect->top - delta;
            out_rect->right = raw_rect->right;
            out_rect->bottom = raw_rect->bottom - delta;
            *out_is_show = false;
            *out_pos = TASKBAR_POS_BOTTOM;
            if (out_inward) *out_inward = mon_bounds->bottom - raw_rect->top;
            return true;
        }
        if (raw_rect->top < mon_bounds->top &&
            raw_rect->bottom <= mon_bounds->top + tbHeight &&
            raw_rect->bottom >= mon_bounds->top - 2) {
            int delta = raw_rect->top - mon_bounds->top;
            out_rect->left = raw_rect->left;
            out_rect->top = raw_rect->top - delta;
            out_rect->right = raw_rect->right;
            out_rect->bottom = raw_rect->bottom - delta;
            *out_is_show = false;
            *out_pos = TASKBAR_POS_TOP;
            if (out_inward) *out_inward = raw_rect->bottom - mon_bounds->top;
            return true;
        }
        return false;
    }

    if (tbHeight > tbWidth && abs(tbHeight - monHeight) <= 4 && abs(raw_rect->top - mon_bounds->top) <= 4) {
        if (abs(raw_rect->left - mon_bounds->left) <= 2 && raw_rect->right <= mon_bounds->right + 2) {
            *out_rect = *raw_rect;
            *out_is_show = true;
            *out_pos = TASKBAR_POS_LEFT;
            if (out_inward) *out_inward = tbWidth;
            return true;
        }
        if (abs(raw_rect->right - mon_bounds->right) <= 2 && raw_rect->left >= mon_bounds->left - 2) {
            *out_rect = *raw_rect;
            *out_is_show = true;
            *out_pos = TASKBAR_POS_RIGHT;
            if (out_inward) *out_inward = tbWidth;
            return true;
        }
        if (raw_rect->left < mon_bounds->left &&
            raw_rect->right <= mon_bounds->left + tbWidth &&
            raw_rect->right >= mon_bounds->left - 2) {
            int delta = raw_rect->left - mon_bounds->left;
            out_rect->left = raw_rect->left - delta;
            out_rect->top = raw_rect->top;
            out_rect->right = raw_rect->right - delta;
            out_rect->bottom = raw_rect->bottom;
            *out_is_show = false;
            *out_pos = TASKBAR_POS_LEFT;
            if (out_inward) *out_inward = raw_rect->right - mon_bounds->left;
            return true;
        }
        if (raw_rect->right > mon_bounds->right &&
            raw_rect->left >= mon_bounds->right - tbWidth &&
            raw_rect->left <= mon_bounds->right + 2) {
            int delta = raw_rect->right - mon_bounds->right;
            out_rect->left = raw_rect->left - delta;
            out_rect->top = raw_rect->top;
            out_rect->right = raw_rect->right - delta;
            out_rect->bottom = raw_rect->bottom;
            *out_is_show = false;
            *out_pos = TASKBAR_POS_RIGHT;
            if (out_inward) *out_inward = mon_bounds->right - raw_rect->left;
            return true;
        }
    }

    return false;
}

bool taskbar_compute_geometry(const RECT *raw_rect, const RECT *mon_bounds,
                              TaskbarPosition *out_pos, bool *out_is_show, RECT *out_rect) {
    return compute_geometry_scored(raw_rect, mon_bounds, out_pos, out_is_show, out_rect, NULL);
}

typedef struct {
    MonBounds items[MAX_TASKBARS];
    int count;
} MonBoundsList;

static BOOL CALLBACK collect_mon_bounds_proc(HMONITOR hMon, HDC hdcMon, LPRECT lprc, LPARAM dwData) {
    (void)hdcMon; (void)lprc;
    MonBoundsList *list = (MonBoundsList *)dwData;
    if (list->count >= MAX_TASKBARS) return FALSE;
    MONITORINFO mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(hMon, &mi)) {
        list->items[list->count].handle = hMon;
        list->items[list->count].bounds = mi.rcMonitor;
        list->count++;
    }
    return TRUE;
}

static bool init_single_taskbar_info(HWND handle, bool is_primary, const MonBoundsList *mons,
                                     HMONITOR prev_mon, TaskbarInfo *out_tb) {
    if (!handle || !out_tb) return false;
    memset(out_tb, 0, sizeof(TaskbarInfo));

    RECT rect;
    if (!GetWindowRect(handle, &rect)) return false;

    int best_rank = 999999;
    TaskbarInfo best_tb;
    memset(&best_tb, 0, sizeof(best_tb));
    bool found = false;

    for (int i = 0; i < mons->count; i++) {
        TaskbarPosition pos = TASKBAR_POS_BOTTOM;
        bool is_show = false;
        RECT restored = {0};
        int inward = 0;
        if (compute_geometry_scored(&rect, &mons->items[i].bounds, &pos, &is_show, &restored, &inward)) {
            int rank;
            if (is_show) {
                rank = 0;
            } else if (inward <= 6) {
                rank = 10 + (inward < 0 ? -inward : inward);
            } else if (prev_mon && mons->items[i].handle == prev_mon) {
                rank = 100;
            } else {
                rank = 1000 + inward;
            }

            if (!found || rank < best_rank) {
                best_rank = rank;
                best_tb.handle = handle;
                best_tb.rect = restored;
                best_tb.is_show = is_show;
                best_tb.is_primary = is_primary;
                best_tb.position = pos;
                best_tb.monitor = mons->items[i].handle;
                found = true;
            }
        }
    }

    if (found) {
        *out_tb = best_tb;
        return true;
    }

    /* Fallback to MonitorFromWindow */
    HMONITOR mon = prev_mon ? prev_mon : MonitorFromWindow(handle, MONITOR_DEFAULTTONEAREST);
    if (!mon) return false;
    MONITORINFO mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi)) return false;

    int monWidth = mi.rcMonitor.right - mi.rcMonitor.left;
    out_tb->handle = handle;
    out_tb->monitor = mon;
    out_tb->is_primary = is_primary;

    if (abs((rect.right - rect.left) - monWidth) <= 2) {
        int bottomDelta = rect.bottom - mi.rcMonitor.bottom;
        if (bottomDelta == 0) {
            out_tb->rect = rect;
            out_tb->is_show = true;
            out_tb->position = TASKBAR_POS_BOTTOM;
            return true;
        }
        if (bottomDelta > 0) {
            out_tb->rect.left = rect.left;
            out_tb->rect.top = rect.top - bottomDelta;
            out_tb->rect.right = rect.right;
            out_tb->rect.bottom = rect.bottom - bottomDelta;
            out_tb->is_show = false;
            out_tb->position = TASKBAR_POS_BOTTOM;
            return true;
        }
        int topDelta = rect.top - mi.rcMonitor.top;
        out_tb->rect.left = rect.left;
        out_tb->rect.top = rect.top - topDelta;
        out_tb->rect.right = rect.right;
        out_tb->rect.bottom = rect.bottom - topDelta;
        out_tb->is_show = (topDelta == 0);
        out_tb->position = TASKBAR_POS_TOP;
        return true;
    }

    int leftDelta = rect.left - mi.rcMonitor.left;
    if (leftDelta == 0) {
        out_tb->rect = rect;
        out_tb->is_show = true;
        out_tb->position = TASKBAR_POS_LEFT;
        return true;
    }
    if (leftDelta < 0) {
        out_tb->rect.left = rect.left - leftDelta;
        out_tb->rect.top = rect.top;
        out_tb->rect.right = rect.right - leftDelta;
        out_tb->rect.bottom = rect.bottom;
        out_tb->is_show = false;
        out_tb->position = TASKBAR_POS_LEFT;
        return true;
    }

    int rightDelta = rect.right - mi.rcMonitor.right;
    out_tb->rect.left = rect.left - rightDelta;
    out_tb->rect.top = rect.top;
    out_tb->rect.right = rect.right - rightDelta;
    out_tb->rect.bottom = rect.bottom;
    out_tb->is_show = (rightDelta == 0);
    out_tb->position = TASKBAR_POS_RIGHT;
    return true;
}

typedef struct {
    HWND handles[MAX_TASKBARS];
    bool is_primary[MAX_TASKBARS];
    int count;
} DiscoveredTaskbars;

static BOOL CALLBACK enum_taskbars_proc(HWND hwnd, LPARAM lParam) {
    DiscoveredTaskbars *dt = (DiscoveredTaskbars *)lParam;
    if (dt->count >= MAX_TASKBARS) return FALSE;
    if (!IsWindowVisible(hwnd)) return TRUE;

    wchar_t cls[64];
    if (GetClassNameW(hwnd, cls, 64) <= 0) return TRUE;

    if (wcscmp(cls, L"Shell_TrayWnd") == 0) {
        dt->handles[dt->count] = hwnd;
        dt->is_primary[dt->count] = true;
        dt->count++;
    } else if (wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0) {
        dt->handles[dt->count] = hwnd;
        dt->is_primary[dt->count] = false;
        dt->count++;
    }
    return TRUE;
}

static void refresh_all_taskbars(void) {
    MonBoundsList mons;
    memset(&mons, 0, sizeof(mons));
    EnumDisplayMonitors(NULL, NULL, collect_mon_bounds_proc, (LPARAM)&mons);

    DiscoveredTaskbars dt;
    memset(&dt, 0, sizeof(dt));
    EnumWindows(enum_taskbars_proc, (LPARAM)&dt);

    TaskbarState next_states[MAX_TASKBARS];
    int next_count = 0;
    memset(next_states, 0, sizeof(next_states));

    /* Place primary taskbar first when present */
    for (int pass = 0; pass < 2; pass++) {
        bool want_primary = (pass == 0);
        for (int i = 0; i < dt.count && next_count < MAX_TASKBARS; i++) {
            if (dt.is_primary[i] != want_primary) continue;

            /* Find prior state for this HWND to preserve hiding stack & monitor */
            int old_idx = -1;
            for (int k = 0; k < g_taskbarCount; k++) {
                if (g_taskbars[k].info.handle == dt.handles[i]) {
                    old_idx = k;
                    break;
                }
            }
            HMONITOR prev_mon = (old_idx >= 0) ? g_taskbars[old_idx].info.monitor : NULL;
            TaskbarInfo info;
            if (init_single_taskbar_info(dt.handles[i], dt.is_primary[i], &mons, prev_mon, &info)) {
                next_states[next_count].info = info;
                if (old_idx >= 0) {
                    next_states[next_count].hiding_windows = g_taskbars[old_idx].hiding_windows;
                    next_states[next_count].last_fg = g_taskbars[old_idx].last_fg;
                }
                next_count++;
            }
        }
    }

    memcpy(g_taskbars, next_states, sizeof(next_states));
    g_taskbarCount = next_count;
}

static double get_primary_display_diagonal_inches(void) {
    if (g_cachedPrimaryDiagonal > 0.0) return g_cachedPrimaryDiagonal;
    HDC hdc = GetDC(NULL);
    if (!hdc) return 0.0;
    int wMm = GetDeviceCaps(hdc, HORZSIZE);
    int hMm = GetDeviceCaps(hdc, VERTSIZE);
    ReleaseDC(NULL, hdc);

    double diagMm = sqrt((double)wMm * (double)wMm + (double)hMm * (double)hMm);
    g_cachedPrimaryDiagonal = diagMm / 25.4;
    return g_cachedPrimaryDiagonal;
}

static BOOL CALLBACK enum_monitors_diag(HMONITOR hMon, HDC hdcMon, LPRECT lprc, LPARAM dwData) {
    (void)hdcMon; (void)lprc;
    double *pMax = (double *)dwData;
    MONITORINFOEXW mi;
    memset(&mi, 0, sizeof(MONITORINFOEXW));
    mi.cbSize = sizeof(MONITORINFOEXW);
    if (GetMonitorInfoW(hMon, (LPMONITORINFO)&mi)) {
        HDC hdc = CreateDCW(L"DISPLAY", mi.szDevice, NULL, NULL);
        if (hdc) {
            int wMm = GetDeviceCaps(hdc, HORZSIZE);
            int hMm = GetDeviceCaps(hdc, VERTSIZE);
            double diagInches = sqrt((double)wMm * (double)wMm + (double)hMm * (double)hMm) / 25.4;
            if (diagInches > *pMax) *pMax = diagInches;
            DeleteDC(hdc);
        }
    }
    return TRUE;
}

static double get_max_display_diagonal_inches(void) {
    if (g_cachedMaxDiagonal > 0.0) return g_cachedMaxDiagonal;
    double maxDiag = 0.0;
    EnumDisplayMonitors(NULL, NULL, enum_monitors_diag, (LPARAM)&maxDiag);
    g_cachedMaxDiagonal = maxDiag;
    return g_cachedMaxDiagonal;
}

static bool is_ignored_shell_class(const wchar_t *cls) {
    if (!cls || !*cls) return false;
    return wcscmp(cls, L"Progman") == 0 ||
           wcscmp(cls, L"WorkerW") == 0 ||
           wcscmp(cls, L"Shell_TrayWnd") == 0 ||
           wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0 ||
           wcscmp(cls, L"Windows.UI.Core.CoreWindow") == 0 ||
           wcscmp(cls, L"TaskListThumbnailWnd") == 0 ||
           wcscmp(cls, L"XamlExplorerHostIslandWindow") == 0 ||
           wcscmp(cls, L"Windows.UI.Composition.DesktopWindowContentBridge") == 0 ||
           wcscmp(cls, L"StartMenuExperienceHost") == 0 ||
           wcscmp(cls, L"MultitaskingViewFrame") == 0 ||
           wcscmp(cls, L"TaskSwitcherWnd") == 0 ||
           wcscmp(cls, L"#32771") == 0 ||
           wcscmp(cls, L"NotifyIconOverflowWindow") == 0 ||
           wcscmp(cls, L"ForegroundStaging") == 0 ||
           wcscmp(cls, L"DV2ControlHost") == 0;
}

static bool get_effective_window_rect(HWND hwnd, RECT *out_rect, bool *out_had_frame) {
    RECT frameRect;
    memset(&frameRect, 0, sizeof(RECT));
    if (g_pfnDwmGetWindowAttribute) {
        if (SUCCEEDED(g_pfnDwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &frameRect, sizeof(RECT)))) {
            if (frameRect.right > frameRect.left && frameRect.bottom > frameRect.top) {
                *out_rect = frameRect;
                if (out_had_frame) *out_had_frame = true;
                return true;
            }
        }
    }
    if (out_had_frame) *out_had_frame = false;
    return GetWindowRect(hwnd, out_rect) != FALSE;
}

static bool is_foreground_fullscreen_on_monitor(HMONITOR taskbarMonitor) {
    if (!taskbarMonitor) return false;
    HWND fg = GetForegroundWindow();
    if (!fg) return false;

    wchar_t cls[128];
    if (GetClassNameW(fg, cls, 128) > 0 && is_ignored_shell_class(cls)) {
        return false;
    }

    HMONITOR mon = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
    if (mon != taskbarMonitor) return false;

    WINDOWPLACEMENT wp;
    memset(&wp, 0, sizeof(WINDOWPLACEMENT));
    wp.length = sizeof(WINDOWPLACEMENT);
    if (GetWindowPlacement(fg, &wp)) {
        if (wp.showCmd == SW_SHOWMAXIMIZED) return false;
    }

    LONG_PTR style = GetWindowLongPtrW(fg, GWL_STYLE);
    if ((style & WS_CAPTION) == WS_CAPTION) return false;

    RECT rect;
    if (!get_effective_window_rect(fg, &rect, NULL)) return false;

    MONITORINFO mi;
    memset(&mi, 0, sizeof(MONITORINFO));
    mi.cbSize = sizeof(MONITORINFO);
    if (!GetMonitorInfoW(mon, &mi)) return false;

    if (rect.left <= mi.rcMonitor.left &&
        rect.top <= mi.rcMonitor.top &&
        rect.right >= mi.rcMonitor.right &&
        rect.bottom >= mi.rcMonitor.bottom) {
        return true;
    }

    return false;
}

static bool is_any_taskbar_monitor_fullscreen(void) {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    HMONITOR fgMon = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
    if (!fgMon) return false;

    for (int i = 0; i < g_taskbarCount; i++) {
        if (g_taskbars[i].info.monitor == fgMon) {
            return is_foreground_fullscreen_on_monitor(fgMon);
        }
    }

    HMONITOR mainMon = get_main_taskbar_monitor();
    if (mainMon == fgMon) {
        return is_foreground_fullscreen_on_monitor(mainMon);
    }
    return false;
}

static TaskbarBehavior check_if_mouse_over(const TaskbarInfo *tb, const AppSettings *settings) {
    if (settings->hide_taskbar_when_fullscreen && is_foreground_fullscreen_on_monitor(tb->monitor)) {
        return TASKBAR_BEHAVIOR_PENDING;
    }

    POINT pt;
    if (!GetCursorPos(&pt)) return TASKBAR_BEHAVIOR_PENDING;

    HWND mouseOver = WindowFromPoint(pt);
    if (!mouseOver) return TASKBAR_BEHAVIOR_PENDING;

    if (mouseOver == tb->handle) return TASKBAR_BEHAVIOR_DO_NOTHING;
    if (GetAncestor(mouseOver, GA_ROOT) == tb->handle) return TASKBAR_BEHAVIOR_DO_NOTHING;

    RECT moRect;
    if (GetWindowRect(mouseOver, &moRect)) {
        if (moRect.top >= tb->rect.top - TRAY_TOLERANCE &&
            moRect.bottom <= tb->rect.bottom + TRAY_TOLERANCE &&
            moRect.left >= tb->rect.left - TRAY_TOLERANCE &&
            moRect.right <= tb->rect.right + TRAY_TOLERANCE) {
            wchar_t cls[64];
            GetClassNameW(mouseOver, cls, 64);
            if (wcscmp(cls, L"Progman") != 0 && wcscmp(cls, L"WorkerW") != 0) {
                return TASKBAR_BEHAVIOR_DO_NOTHING;
            }
        }
    }

    if (set_contains(&g_nonMouseOverShowHandleSet, mouseOver)) {
        return TASKBAR_BEHAVIOR_PENDING;
    }

    wchar_t cls[64];
    GetClassNameW(mouseOver, cls, 64);
    if (wcscmp(cls, L"TaskListThumbnailWnd") == 0) {
        if (MonitorFromWindow(mouseOver, MONITOR_DEFAULTTONEAREST) == tb->monitor) {
            return TASKBAR_BEHAVIOR_SHOW;
        }
        return TASKBAR_BEHAVIOR_PENDING;
    }

    set_add(&g_nonMouseOverShowHandleSet, mouseOver);
    return TASKBAR_BEHAVIOR_PENDING;
}

static bool is_window_invisible(HWND hwnd) {
    if (!IsWindowVisible(hwnd)) return true;
    if (g_pfnDwmGetWindowAttribute) {
        BOOL cloaked = FALSE;
        if (SUCCEEDED(g_pfnDwmGetWindowAttribute(hwnd, 14 /* DWMWA_CLOAKED */, &cloaked, sizeof(cloaked))) && cloaked) {
            return true;
        }
    }
    return false;
}

static bool rects_intersect_strict(const RECT *a, const RECT *b) {
    return a->bottom > b->top &&
           a->top < b->bottom &&
           a->left < b->right &&
           a->right > b->left;
}

static bool area_compare(const RECT *winRect, HMONITOR mon) {
    MONITORINFO mi;
    memset(&mi, 0, sizeof(MONITORINFO));
    mi.cbSize = sizeof(MONITORINFO);
    if (mon && GetMonitorInfoW(mon, &mi)) {
        long long monArea = (long long)(mi.rcMonitor.right - mi.rcMonitor.left) * (mi.rcMonitor.bottom - mi.rcMonitor.top);
        long long winArea = (long long)(winRect->bottom - winRect->top) * (winRect->right - winRect->left);
        return (8 * winArea > monArea) || (winArea > 25000);
    }
    return true;
}

static bool check_if_window_should_hide_taskbar(const TaskbarInfo *tb, HWND hwnd) {
    if (!hwnd || hwnd == tb->handle || is_window_invisible(hwnd) || IsIconic(hwnd)) return false;

    HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    bool is_zoomed = (IsZoomed(hwnd) != FALSE);
    if (mon != tb->monitor && is_zoomed) return false;

    RECT rect;
    bool had_frame = false;
    if (!get_effective_window_rect(hwnd, &rect, &had_frame)) return false;
    if (!had_frame && mon != tb->monitor) return false;

    if (!rects_intersect_strict(&rect, &tb->rect)) return false;

    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0) return false;

    return true;
}

typedef struct {
    VisibleWinInfo items[MAX_ENUM_WINDOWS];
    int count;
    HWND fg;
} VisibleWinList;

static BOOL CALLBACK enum_visible_windows_proc(HWND hwnd, LPARAM lParam) {
    VisibleWinList *list = (VisibleWinList *)lParam;
    if (list->count >= MAX_ENUM_WINDOWS) return FALSE;
    if (is_window_invisible(hwnd) || IsIconic(hwnd)) return TRUE;

    wchar_t cls[128];
    if (GetClassNameW(hwnd, cls, 128) <= 0) return TRUE;
    if (is_ignored_shell_class(cls)) return TRUE;

    if (hwnd != list->fg) {
        LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        if (ex & WS_EX_TOOLWINDOW) return TRUE;
        if ((ex & WS_EX_NOACTIVATE) && !(ex & WS_EX_APPWINDOW)) return TRUE;
        if (ex & WS_EX_TRANSPARENT) return TRUE;
    }

    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0) return TRUE;

    RECT rect;
    bool had_frame = false;
    if (!get_effective_window_rect(hwnd, &rect, &had_frame)) return TRUE;
    if (rect.right <= rect.left || rect.bottom <= rect.top) return TRUE;

    HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    if (!mon) return TRUE;

    bool is_zoomed = (IsZoomed(hwnd) != FALSE);
    if (!had_frame && is_zoomed) {
        MONITORINFO mi;
        memset(&mi, 0, sizeof(mi));
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(mon, &mi)) {
            if (rect.left < mi.rcMonitor.left) rect.left = mi.rcMonitor.left;
            if (rect.top < mi.rcMonitor.top) rect.top = mi.rcMonitor.top;
            if (rect.right > mi.rcMonitor.right) rect.right = mi.rcMonitor.right;
            if (rect.bottom > mi.rcMonitor.bottom) rect.bottom = mi.rcMonitor.bottom;
        }
    }

    VisibleWinInfo *v = &list->items[list->count++];
    v->hwnd = hwnd;
    v->rect = rect;
    v->monitor = mon;
    v->is_zoomed = is_zoomed;
    return TRUE;
}

static HWND get_taskbar_sample_window(const TaskbarInfo *tb) {
    POINT pt;
    switch (tb->position) {
        case TASKBAR_POS_BOTTOM:
            pt.x = tb->rect.left + (tb->rect.right - tb->rect.left) / 2;
            pt.y = tb->rect.top;
            break;
        case TASKBAR_POS_LEFT:
            pt.x = tb->rect.right;
            pt.y = tb->rect.top + (tb->rect.bottom - tb->rect.top) / 2;
            break;
        case TASKBAR_POS_RIGHT:
            pt.x = tb->rect.left;
            pt.y = tb->rect.top + (tb->rect.bottom - tb->rect.top) / 2;
            break;
        case TASKBAR_POS_TOP:
            pt.x = tb->rect.left + (tb->rect.right - tb->rect.left) / 2;
            pt.y = tb->rect.bottom;
            break;
        default:
            pt.x = tb->rect.left + (tb->rect.right - tb->rect.left) / 2;
            pt.y = tb->rect.top;
            break;
    }
    return WindowFromPoint(pt);
}

static bool check_if_desktop_show(const TaskbarInfo *tb) {
    HWND w = get_taskbar_sample_window(tb);
    if (!w || w == tb->handle) return false;

    HWND root = GetAncestor(w, GA_ROOT);
    if (!root || root == tb->handle) return false;

    if (set_contains(&g_desktopHandleSet, root)) return true;
    if (set_contains(&g_nonDesktopShowHandleSet, root)) return false;

    wchar_t cls[64];
    GetClassNameW(root, cls, 64);
    if (wcscmp(cls, L"Progman") == 0 || wcscmp(cls, L"WorkerW") == 0) {
        set_add(&g_desktopHandleSet, root);
        return true;
    }

    set_add(&g_nonDesktopShowHandleSet, root);
    return false;
}

static bool has_live_stack_obscurer(TaskbarState *st) {
    while (st->hiding_windows.count > 0) {
        HWND top = stack_peek(&st->hiding_windows);
        if (!IsWindow(top)) {
            stack_pop(&st->hiding_windows);
            continue;
        }
        if (check_if_window_should_hide_taskbar(&st->info, top)) {
            return true;
        }
        stack_pop(&st->hiding_windows);
    }
    return false;
}

static bool evaluate_single_taskbar_obscured(TaskbarState *st, const VisibleWinList *wins) {
    const TaskbarInfo *tb = &st->info;
    HWND fg = wins->fg;

    if (fg && (fg == tb->handle || set_contains(&g_desktopHandleSet, fg))) {
        st->last_fg = fg;
    } else if (fg && !is_window_invisible(fg) && !IsIconic(fg)) {
        HMONITOR fgMon = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
        if (fgMon == tb->monitor) {
            RECT fgRect;
            if (get_effective_window_rect(fg, &fgRect, NULL) && rects_intersect_strict(&fgRect, &tb->rect)) {
                DWORD pid = 0;
                GetWindowThreadProcessId(fg, &pid);
                if (pid != 0) {
                    if (set_contains(&g_nonForegroundShowHandleSet, fg)) {
                        if (!stack_contains(&st->hiding_windows, fg) && area_compare(&fgRect, fgMon)) {
                            stack_push(&st->hiding_windows, fg);
                        }
                        st->last_fg = fg;
                        return true;
                    }
                    wchar_t cls[128];
                    GetClassNameW(fg, cls, 128);
                    if (wcscmp(cls, L"Progman") == 0 || wcscmp(cls, L"WorkerW") == 0) {
                        set_add(&g_desktopHandleSet, fg);
                    } else if (!is_ignored_shell_class(cls)) {
                        set_add(&g_nonForegroundShowHandleSet, fg);
                        if (!stack_contains(&st->hiding_windows, fg) && area_compare(&fgRect, fgMon)) {
                            stack_push(&st->hiding_windows, fg);
                        }
                        st->last_fg = fg;
                        return true;
                    }
                }
            }
            st->last_fg = fg;
        }
    }

    if (has_live_stack_obscurer(st)) {
        return true;
    }

    /* Check any visible non-tool application window intersecting this taskbar on its monitor */
    for (int i = 0; i < wins->count; i++) {
        const VisibleWinInfo *v = &wins->items[i];
        if (v->is_zoomed && v->monitor != tb->monitor) continue;
        if (!rects_intersect_strict(&v->rect, &tb->rect)) continue;
        if (v->hwnd == fg || v->monitor == tb->monitor) {
            if (v->hwnd == fg || area_compare(&v->rect, tb->monitor)) {
                if (!stack_contains(&st->hiding_windows, v->hwnd) && area_compare(&v->rect, tb->monitor)) {
                    stack_push(&st->hiding_windows, v->hwnd);
                }
                return true;
            }
        }
    }

    (void)check_if_desktop_show(tb);
    return false;
}

TaskbarMultiAction taskbar_decide_multi_action(const TaskbarInfo *taskbars, const bool *want_show,
                                               const bool *mouse_hover, int count,
                                               HMONITOR preferred_monitor) {
    TaskbarMultiAction act;
    memset(&act, 0, sizeof(act));
    if (!taskbars || !want_show || !mouse_hover || count <= 0) return act;

    bool any_hover = false;
    bool any_want_show = false;
    bool any_currently_shown = false;

    for (int i = 0; i < count; i++) {
        if (mouse_hover[i]) any_hover = true;
        if (want_show[i]) any_want_show = true;
        if (taskbars[i].is_show) any_currently_shown = true;
    }

    if (any_hover) {
        return act;
    }

    if (!any_want_show) {
        if (any_currently_shown) {
            act.send_hide = true;
        }
        return act;
    }

    int best_idx = -1;
    if (preferred_monitor) {
        for (int i = 0; i < count; i++) {
            if (want_show[i] && taskbars[i].monitor == preferred_monitor) {
                best_idx = i;
                break;
            }
        }
    }
    if (best_idx < 0) {
        for (int i = 0; i < count; i++) {
            if (want_show[i] && taskbars[i].is_show) {
                best_idx = i;
                break;
            }
        }
    }
    if (best_idx < 0) {
        for (int i = 0; i < count; i++) {
            if (want_show[i] && taskbars[i].is_primary) {
                best_idx = i;
                break;
            }
        }
    }
    if (best_idx < 0) {
        for (int i = 0; i < count; i++) {
            if (want_show[i]) {
                best_idx = i;
                break;
            }
        }
    }

    if (best_idx >= 0) {
        bool other_obscured_shown = false;
        for (int i = 0; i < count; i++) {
            if (i != best_idx && !want_show[i] && taskbars[i].is_show) {
                other_obscured_shown = true;
                break;
            }
        }
        if (!taskbars[best_idx].is_show || other_obscured_shown) {
            act.send_show = true;
            act.show_monitor = taskbars[best_idx].monitor;
        }
    }

    return act;
}

void taskbar_engine_tick(const AppSettings *settings) {
    if (!settings || settings->auto_mode != AUTO_MODE_AUTO) {
        return;
    }

    /* Every 5 ticks (625 ms): re-evaluate environment & discover primary/secondary taskbars */
    if (g_timerCount % 5 == 0) {
        double currentDiag = (settings->detection_mode == SCREEN_DETECTION_ANY) ?
            get_max_display_diagonal_inches() : get_primary_display_diagonal_inches();

        if (!settings->disable_large_screen_override && currentDiag > settings->large_screen_threshold) {
            HWND h = get_main_taskbar_handle();
            if (h) cancel_autohide(h);
            g_taskbarCount = 0;
        } else {
            refresh_all_taskbars();
            if (settings->hide_taskbar_when_fullscreen && is_any_taskbar_monitor_fullscreen()) {
                HWND h = get_main_taskbar_handle();
                if (h) cancel_autohide(h);
                g_taskbarCount = 0;
            } else {
                HWND h = get_main_taskbar_handle();
                if (h && is_not_autohide(h)) {
                    set_autohide(h);
                }
            }
        }
    }

    if (g_taskbarCount > 0) {
        TaskbarInfo infos[MAX_TASKBARS];
        bool want_show[MAX_TASKBARS];
        bool mouse_hover[MAX_TASKBARS];
        bool need_window_scan = false;

        for (int i = 0; i < g_taskbarCount; i++) {
            infos[i] = g_taskbars[i].info;
            want_show[i] = false;
            mouse_hover[i] = false;

            TaskbarBehavior beh = check_if_mouse_over(&infos[i], settings);
            if (beh == TASKBAR_BEHAVIOR_DO_NOTHING) {
                mouse_hover[i] = true;
                want_show[i] = true;
            } else if (beh == TASKBAR_BEHAVIOR_SHOW) {
                want_show[i] = true;
            } else {
                need_window_scan = true;
            }
        }

        VisibleWinList wins;
        memset(&wins, 0, sizeof(wins));
        wins.fg = GetForegroundWindow();
        if (need_window_scan) {
            EnumWindows(enum_visible_windows_proc, (LPARAM)&wins);
        }

        for (int i = 0; i < g_taskbarCount; i++) {
            if (!mouse_hover[i] && !want_show[i]) {
                bool obscured = evaluate_single_taskbar_obscured(&g_taskbars[i], &wins);
                want_show[i] = !obscured;
            }
        }

        HMONITOR preferred_mon = NULL;
        if (wins.fg) {
            preferred_mon = MonitorFromWindow(wins.fg, MONITOR_DEFAULTTONEAREST);
        }
        bool pref_is_clear = false;
        for (int i = 0; i < g_taskbarCount; i++) {
            if (infos[i].monitor == preferred_mon && want_show[i]) {
                pref_is_clear = true;
                break;
            }
        }
        if (!pref_is_clear) {
            POINT pt;
            if (GetCursorPos(&pt)) {
                preferred_mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
            }
        }

        TaskbarMultiAction act = taskbar_decide_multi_action(infos, want_show, mouse_hover,
                                                             g_taskbarCount, preferred_mon);
        HWND hMain = get_main_taskbar_handle();
        if (hMain) {
            if (act.send_show) {
                PostMessageW(hMain, TRAY_BAR_FLAG, (WPARAM)1, (LPARAM)act.show_monitor);
            } else if (act.send_hide) {
                PostMessageW(hMain, TRAY_BAR_FLAG, 0, 0);
            }
        }
    }

    g_timerCount++;

    /* Clear caches every 7200 ticks (15 mins) */
    if (g_timerCount > 7200) {
        g_timerCount = 0;
        set_clear(&g_desktopHandleSet);
        set_clear(&g_nonMouseOverShowHandleSet);
        set_clear(&g_nonDesktopShowHandleSet);
        set_clear(&g_nonForegroundShowHandleSet);
    }
}

void taskbar_engine_restore(bool show_taskbar) {
    HWND h = get_main_taskbar_handle();
    if (h) {
        if (show_taskbar) {
            cancel_autohide(h);
            HMONITOR mon = get_main_taskbar_monitor();
            PostMessageW(h, TRAY_BAR_FLAG, (WPARAM)1, (LPARAM)mon);
        } else {
            if (is_not_autohide(h)) {
                set_autohide(h);
            }
            PostMessageW(h, TRAY_BAR_FLAG, 0, 0);
        }
    }
}

void taskbar_engine_stop(const AppSettings *settings) {
    taskbar_engine_restore(settings ? settings->show_taskbar_when_exit : true);
    if (g_hDwmapi) {
        FreeLibrary(g_hDwmapi);
        g_hDwmapi = NULL;
        g_pfnDwmGetWindowAttribute = NULL;
    }
}
