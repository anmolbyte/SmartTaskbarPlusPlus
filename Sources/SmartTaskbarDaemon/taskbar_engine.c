#include "taskbar_engine.h"
#include "brightness.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <dwmapi.h>

#define TRAY_BAR_FLAG           0x05D1
#define TRAY_TOLERANCE          6
#define MAX_STACK               64
#define MAX_ENUM_WINDOWS        512
#define MIN_SHOWN_THICKNESS     16
#define HIDE_GRACE_MS           350ULL
#define RETRY_SETTLE_MS         750ULL
#define FLYOUT_WND_CLASS        L"SmartTaskbar_Brightness_Flyout_Class"
#define SUBMENU_WND_CLASS       L"SmartTaskbar_Submenu_Flyout_Class"

typedef HRESULT (WINAPI *pfnDwmGetWindowAttribute)(HWND, DWORD, PVOID, DWORD);
typedef HRESULT (WINAPI *pfnGetDpiForMonitor)(HMONITOR, int, UINT *, UINT *);
static pfnDwmGetWindowAttribute g_pfnDwmGetWindowAttribute = NULL;
static HMODULE g_hDwmapi = NULL;
static bool g_ownsDwmapiRef = false;
static pfnGetDpiForMonitor g_pfnGetDpiForMonitor = NULL;
static HMODULE g_hShcore = NULL;
static bool g_ownsShcoreRef = false;
static bool g_isWin11 = false;
static bool g_winVerChecked = false;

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

typedef struct {
    TaskbarInfo info;
    HandleStack hiding_windows;
    HWND last_fg;
    int full_thickness;
} TaskbarState;

typedef struct {
    HMONITOR handle;
    RECT bounds;
} MonBounds;

typedef struct {
    MonBounds items[MAX_TASKBARS];
    int count;
} MonBoundsList;

typedef struct {
    HWND hwnd;
    RECT rect;
    HMONITOR monitor;
    bool is_zoomed;
    bool had_frame;
} VisibleWinInfo;

/* Engine State */
static int g_timerCount = 0;
static TaskbarState g_taskbars[MAX_TASKBARS];
static int g_taskbarCount = 0;
static MonBoundsList g_cachedMons;

static double g_cachedPrimaryDiagonal = 0.0;
static double g_cachedMaxDiagonal = 0.0;
static bool g_hasPrimaryDiagCache = false;
static bool g_hasMaxDiagCache = false;

static bool g_needDiscovery = true;
static bool g_fastTickRequested = true;
static ULONGLONG g_lastHoverOrMenuTick = 0;
static TaskbarDispatchLatch g_dispatchLatch;
static bool g_lastAutoHideChecked = false;
static bool g_wasFullscreenPaused = false;
static ULONGLONG g_lastFullscreenHideTick = 0;
static ULONGLONG g_lastAppBarSetTick = 0;
static bool g_lastAppBarWantAutoHide = false;
static bool g_cachedAllowHiddenSec = false;

static bool is_window_invisible(HWND hwnd);

typedef struct {
    int cand;
    int streak;
} ShrinkTrack;
static ShrinkTrack g_shrinkTrack[MAX_TASKBARS];

static bool detect_is_windows_11(void) {
    if (g_winVerChecked) return g_isWin11;
    g_winVerChecked = true;
    HMODULE hNt = GetModuleHandleW(L"ntdll.dll");
    if (!hNt) return false;

    typedef LONG (WINAPI *pfnRtlGetVersion)(OSVERSIONINFOW *);
    FARPROC p = GetProcAddress(hNt, "RtlGetVersion");
    pfnRtlGetVersion fn = NULL;
    memcpy(&fn, &p, sizeof(fn));
    if (fn) {
        OSVERSIONINFOW osvi;
        memset(&osvi, 0, sizeof(osvi));
        osvi.dwOSVersionInfoSize = sizeof(osvi);
        if (fn(&osvi) == 0) {
            g_isWin11 = (osvi.dwMajorVersion > 10) ||
                        (osvi.dwMajorVersion == 10 && osvi.dwBuildNumber >= 22000);
        }
    }
    return g_isWin11;
}

void taskbar_engine_invalidate_cache(void) {
    g_cachedPrimaryDiagonal = 0.0;
    g_cachedMaxDiagonal = 0.0;
    g_hasPrimaryDiagCache = false;
    g_hasMaxDiagCache = false;
    g_needDiscovery = true;
    g_fastTickRequested = true;
    memset(&g_dispatchLatch, 0, sizeof(g_dispatchLatch));
    g_lastAutoHideChecked = false;
    g_wasFullscreenPaused = false;
    g_lastFullscreenHideTick = 0;
    g_lastHoverOrMenuTick = 0;
    memset(g_shrinkTrack, 0, sizeof(g_shrinkTrack));
    for (int i = 0; i < MAX_TASKBARS; i++) {
        stack_clear(&g_taskbars[i].hiding_windows);
        g_taskbars[i].last_fg = NULL;
        g_taskbars[i].full_thickness = 0;
    }
}

void taskbar_engine_on_shell_event(void) {
    g_fastTickRequested = true;
}

bool taskbar_engine_needs_fast_tick(void) {
    if (g_fastTickRequested || g_needDiscovery) return true;
    if (g_lastHoverOrMenuTick != 0 && (GetTickCount64() - g_lastHoverOrMenuTick) < (HIDE_GRACE_MS + 250ULL)) {
        return true;
    }
    return false;
}

void taskbar_engine_init(HWND hwnd_main) {
    (void)hwnd_main;
    memset(g_taskbars, 0, sizeof(g_taskbars));
    memset(&g_cachedMons, 0, sizeof(g_cachedMons));
    g_taskbarCount = 0;
    g_lastAppBarSetTick = 0;
    g_lastAppBarWantAutoHide = false;
    g_cachedAllowHiddenSec = false;
    detect_is_windows_11();
    taskbar_engine_invalidate_cache();

    if (!g_pfnDwmGetWindowAttribute) {
        HMODULE hMod = GetModuleHandleW(L"dwmapi.dll");
        if (!hMod) {
            hMod = LoadLibraryW(L"dwmapi.dll");
            g_ownsDwmapiRef = (hMod != NULL);
        }
        g_hDwmapi = hMod;
        if (g_hDwmapi) {
            FARPROC proc = GetProcAddress(g_hDwmapi, "DwmGetWindowAttribute");
            memcpy(&g_pfnDwmGetWindowAttribute, &proc, sizeof(proc));
        }
    }

    if (!g_pfnGetDpiForMonitor) {
        HMODULE hSh = GetModuleHandleW(L"shcore.dll");
        if (!hSh) {
            hSh = LoadLibraryW(L"shcore.dll");
            g_ownsShcoreRef = (hSh != NULL);
        }
        g_hShcore = hSh;
        if (g_hShcore) {
            FARPROC proc = GetProcAddress(g_hShcore, "GetDpiForMonitor");
            memcpy(&g_pfnGetDpiForMonitor, &proc, sizeof(proc));
        }
    }
}

static HWND get_main_taskbar_handle(void) {
    for (int i = 0; i < g_taskbarCount; i++) {
        if (g_taskbars[i].info.is_primary && IsWindow(g_taskbars[i].info.handle)) {
            return g_taskbars[i].info.handle;
        }
    }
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

    /* Horizontal taskbars (Bottom / Top) */
    if (tbWidth >= tbHeight && abs(tbWidth - monWidth) <= 8 && abs(raw_rect->left - mon_bounds->left) <= 8) {
        if (abs(raw_rect->bottom - mon_bounds->bottom) <= 3 && raw_rect->top >= mon_bounds->top - 3) {
            *out_rect = *raw_rect;
            *out_is_show = (tbHeight >= MIN_SHOWN_THICKNESS);
            *out_pos = TASKBAR_POS_BOTTOM;
            if (out_inward) *out_inward = tbHeight;
            return true;
        }
        if (abs(raw_rect->top - mon_bounds->top) <= 3 && raw_rect->bottom <= mon_bounds->bottom + 3) {
            *out_rect = *raw_rect;
            *out_is_show = (tbHeight >= MIN_SHOWN_THICKNESS);
            *out_pos = TASKBAR_POS_TOP;
            if (out_inward) *out_inward = tbHeight;
            return true;
        }
        if (raw_rect->bottom > mon_bounds->bottom + 3 &&
            raw_rect->top >= mon_bounds->bottom - tbHeight &&
            raw_rect->top <= mon_bounds->bottom + 8) {
            int delta = raw_rect->bottom - mon_bounds->bottom;
            int inward = mon_bounds->bottom - raw_rect->top;
            out_rect->left = raw_rect->left;
            out_rect->top = raw_rect->top - delta;
            out_rect->right = raw_rect->right;
            out_rect->bottom = raw_rect->bottom - delta;
            *out_is_show = (inward >= MIN_SHOWN_THICKNESS);
            *out_pos = TASKBAR_POS_BOTTOM;
            if (out_inward) *out_inward = inward;
            return true;
        }
        if (raw_rect->top < mon_bounds->top - 3 &&
            raw_rect->bottom <= mon_bounds->top + tbHeight &&
            raw_rect->bottom >= mon_bounds->top - 8) {
            int delta = raw_rect->top - mon_bounds->top;
            int inward = raw_rect->bottom - mon_bounds->top;
            out_rect->left = raw_rect->left;
            out_rect->top = raw_rect->top - delta;
            out_rect->right = raw_rect->right;
            out_rect->bottom = raw_rect->bottom - delta;
            *out_is_show = (inward >= MIN_SHOWN_THICKNESS);
            *out_pos = TASKBAR_POS_TOP;
            if (out_inward) *out_inward = inward;
            return true;
        }
        return false;
    }

    /* Vertical taskbars (Left / Right) */
    if (tbHeight > tbWidth && abs(tbHeight - monHeight) <= 8 && abs(raw_rect->top - mon_bounds->top) <= 8) {
        if (abs(raw_rect->left - mon_bounds->left) <= 3 && raw_rect->right <= mon_bounds->right + 3) {
            *out_rect = *raw_rect;
            *out_is_show = (tbWidth >= MIN_SHOWN_THICKNESS);
            *out_pos = TASKBAR_POS_LEFT;
            if (out_inward) *out_inward = tbWidth;
            return true;
        }
        if (abs(raw_rect->right - mon_bounds->right) <= 3 && raw_rect->left >= mon_bounds->left - 3) {
            *out_rect = *raw_rect;
            *out_is_show = (tbWidth >= MIN_SHOWN_THICKNESS);
            *out_pos = TASKBAR_POS_RIGHT;
            if (out_inward) *out_inward = tbWidth;
            return true;
        }
        if (raw_rect->left < mon_bounds->left - 3 &&
            raw_rect->right <= mon_bounds->left + tbWidth &&
            raw_rect->right >= mon_bounds->left - 8) {
            int delta = raw_rect->left - mon_bounds->left;
            int inward = raw_rect->right - mon_bounds->left;
            out_rect->left = raw_rect->left - delta;
            out_rect->top = raw_rect->top;
            out_rect->right = raw_rect->right - delta;
            out_rect->bottom = raw_rect->bottom;
            *out_is_show = (inward >= MIN_SHOWN_THICKNESS);
            *out_pos = TASKBAR_POS_LEFT;
            if (out_inward) *out_inward = inward;
            return true;
        }
        if (raw_rect->right > mon_bounds->right + 3 &&
            raw_rect->left >= mon_bounds->right - tbWidth &&
            raw_rect->left <= mon_bounds->right + 8) {
            int delta = raw_rect->right - mon_bounds->right;
            int inward = mon_bounds->right - raw_rect->left;
            out_rect->left = raw_rect->left - delta;
            out_rect->top = raw_rect->top;
            out_rect->right = raw_rect->right - delta;
            out_rect->bottom = raw_rect->bottom;
            *out_is_show = (inward >= MIN_SHOWN_THICKNESS);
            *out_pos = TASKBAR_POS_RIGHT;
            if (out_inward) *out_inward = inward;
            return true;
        }
    }

    return false;
}

bool taskbar_compute_geometry(const RECT *raw_rect, const RECT *mon_bounds,
                              TaskbarPosition *out_pos, bool *out_is_show, RECT *out_rect) {
    return compute_geometry_scored(raw_rect, mon_bounds, out_pos, out_is_show, out_rect, NULL);
}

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

static UINT get_monitor_dpi_local(HMONITOR hMon) {
    if (g_pfnGetDpiForMonitor && hMon) {
        UINT dpiX = 96, dpiY = 96;
        if (SUCCEEDED(g_pfnGetDpiForMonitor(hMon, 0 /* MDT_EFFECTIVE_DPI */, &dpiX, &dpiY)) && dpiX > 0) {
            return dpiX;
        }
    }
    return 96;
}

static int get_default_taskbar_thickness(HMONITOR hMon, TaskbarPosition pos) {
    UINT dpi = get_monitor_dpi_local(hMon);
    int base = (pos == TASKBAR_POS_BOTTOM || pos == TASKBAR_POS_TOP)
        ? (detect_is_windows_11() ? 48 : 40)
        : 64;
    return MulDiv(base, (int)dpi, 96);
}

static void stabilize_taskbar_rect(TaskbarInfo *tb, int *io_full_thickness, int measured_inward) {
    if (!tb || !io_full_thickness) return;

    int trackIdx = -1;
    for (int i = 0; i < MAX_TASKBARS; i++) {
        if (io_full_thickness == &g_taskbars[i].full_thickness) {
            trackIdx = i;
            break;
        }
    }

    if (tb->is_show && measured_inward >= MIN_SHOWN_THICKNESS) {
        if (measured_inward > *io_full_thickness) {
            *io_full_thickness = measured_inward;
            if (trackIdx >= 0) {
                g_shrinkTrack[trackIdx].cand = 0;
                g_shrinkTrack[trackIdx].streak = 0;
            }
        } else if (measured_inward == *io_full_thickness) {
            if (trackIdx >= 0) {
                g_shrinkTrack[trackIdx].cand = 0;
                g_shrinkTrack[trackIdx].streak = 0;
            }
        } else if (trackIdx >= 0) {
            if (g_shrinkTrack[trackIdx].cand == measured_inward) {
                if (++g_shrinkTrack[trackIdx].streak >= 3) {
                    *io_full_thickness = measured_inward;
                    g_shrinkTrack[trackIdx].cand = 0;
                    g_shrinkTrack[trackIdx].streak = 0;
                }
            } else {
                g_shrinkTrack[trackIdx].cand = measured_inward;
                g_shrinkTrack[trackIdx].streak = 1;
            }
        }
    } else if (trackIdx >= 0) {
        g_shrinkTrack[trackIdx].cand = 0;
        g_shrinkTrack[trackIdx].streak = 0;
    }

    int target = (*io_full_thickness >= MIN_SHOWN_THICKNESS)
        ? *io_full_thickness
        : get_default_taskbar_thickness(tb->monitor, tb->position);

    if (tb->position == TASKBAR_POS_BOTTOM || tb->position == TASKBAR_POS_TOP) {
        int curH = tb->rect.bottom - tb->rect.top;
        if (curH < target) {
            if (tb->position == TASKBAR_POS_BOTTOM) {
                tb->rect.top = tb->rect.bottom - target;
            } else {
                tb->rect.bottom = tb->rect.top + target;
            }
        }
    } else {
        int curW = tb->rect.right - tb->rect.left;
        if (curW < target) {
            if (tb->position == TASKBAR_POS_LEFT) {
                tb->rect.right = tb->rect.left + target;
            } else {
                tb->rect.left = tb->rect.right - target;
            }
        }
    }
}

static void finalize_taskbar_geometry(HWND handle, TaskbarInfo *tb, int *io_full_thickness, int measured_inward) {
    if (!tb) return;
    if (tb->is_show && handle && is_window_invisible(handle)) {
        tb->is_show = false;
    }
    stabilize_taskbar_rect(tb, io_full_thickness, measured_inward);
}

static bool init_single_taskbar_info(HWND handle, bool is_primary, const MonBoundsList *mons,
                                     HMONITOR prev_mon, int *io_full_thickness, TaskbarInfo *out_tb) {
    if (!handle || !out_tb) return false;
    memset(out_tb, 0, sizeof(TaskbarInfo));

    RECT rect;
    if (!GetWindowRect(handle, &rect)) return false;

    int best_rank = 999999;
    int best_inward = 0;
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
            } else if (inward <= 10) {
                rank = 10 + (inward < 0 ? -inward : inward);
            } else if (prev_mon && mons->items[i].handle == prev_mon) {
                rank = 100;
            } else {
                rank = 1000 + inward;
            }

            if (!found || rank < best_rank) {
                best_rank = rank;
                best_inward = inward;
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
        finalize_taskbar_geometry(handle, &best_tb, io_full_thickness, best_inward);
        *out_tb = best_tb;
        return true;
    }

    /* Fallback to MonitorFromWindow (re-query if cached prev_mon is stale) */
    HMONITOR mon = NULL;
    MONITORINFO mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    if (prev_mon && GetMonitorInfoW(prev_mon, &mi)) {
        mon = prev_mon;
    } else {
        mon = MonitorFromWindow(handle, MONITOR_DEFAULTTONEAREST);
        if (!mon || !GetMonitorInfoW(mon, &mi)) return false;
    }

    int monWidth = mi.rcMonitor.right - mi.rcMonitor.left;
    int tbHeight = rect.bottom - rect.top;
    int tbWidth = rect.right - rect.left;
    out_tb->handle = handle;
    out_tb->monitor = mon;
    out_tb->is_primary = is_primary;

    int inward = 0;
    if (abs(tbWidth - monWidth) <= 8) {
        int bottomDelta = rect.bottom - mi.rcMonitor.bottom;
        if (abs(bottomDelta) <= 3) {
            out_tb->rect = rect;
            out_tb->is_show = (tbHeight >= MIN_SHOWN_THICKNESS);
            out_tb->position = TASKBAR_POS_BOTTOM;
            inward = tbHeight;
        } else if (bottomDelta > 3) {
            inward = mi.rcMonitor.bottom - rect.top;
            out_tb->rect.left = rect.left;
            out_tb->rect.top = rect.top - bottomDelta;
            out_tb->rect.right = rect.right;
            out_tb->rect.bottom = rect.bottom - bottomDelta;
            out_tb->is_show = (inward >= MIN_SHOWN_THICKNESS);
            out_tb->position = TASKBAR_POS_BOTTOM;
        } else {
            int topDelta = rect.top - mi.rcMonitor.top;
            inward = rect.bottom - mi.rcMonitor.top;
            out_tb->rect.left = rect.left;
            out_tb->rect.top = rect.top - topDelta;
            out_tb->rect.right = rect.right;
            out_tb->rect.bottom = rect.bottom - topDelta;
            out_tb->is_show = (inward >= MIN_SHOWN_THICKNESS);
            out_tb->position = TASKBAR_POS_TOP;
        }
        finalize_taskbar_geometry(handle, out_tb, io_full_thickness, inward);
        return true;
    }

    int leftDelta = rect.left - mi.rcMonitor.left;
    if (abs(leftDelta) <= 3) {
        out_tb->rect = rect;
        out_tb->is_show = (tbWidth >= MIN_SHOWN_THICKNESS);
        out_tb->position = TASKBAR_POS_LEFT;
        inward = tbWidth;
    } else if (leftDelta < -3) {
        inward = rect.right - mi.rcMonitor.left;
        out_tb->rect.left = rect.left - leftDelta;
        out_tb->rect.top = rect.top;
        out_tb->rect.right = rect.right - leftDelta;
        out_tb->rect.bottom = rect.bottom;
        out_tb->is_show = (inward >= MIN_SHOWN_THICKNESS);
        out_tb->position = TASKBAR_POS_LEFT;
    } else {
        int rightDelta = rect.right - mi.rcMonitor.right;
        inward = mi.rcMonitor.right - rect.left;
        out_tb->rect.left = rect.left - rightDelta;
        out_tb->rect.top = rect.top;
        out_tb->rect.right = rect.right - rightDelta;
        out_tb->rect.bottom = rect.bottom;
        out_tb->is_show = (inward >= MIN_SHOWN_THICKNESS);
        out_tb->position = TASKBAR_POS_RIGHT;
    }
    finalize_taskbar_geometry(handle, out_tb, io_full_thickness, inward);
    return true;
}

typedef struct {
    HWND handles[MAX_TASKBARS];
    bool is_primary[MAX_TASKBARS];
    int count;
    bool allow_hidden_secondary;
} DiscoveredTaskbars;

static bool is_secondary_taskbar_enabled_in_prefs(void) {
    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced",
                      0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return true;
    }
    DWORD val = 1, type = 0, cb = sizeof(val);
    bool enabled = true;
    if (RegQueryValueExW(hKey, L"MMTaskbarEnabled", NULL, &type, (LPBYTE)&val, &cb) == ERROR_SUCCESS &&
        type == REG_DWORD) {
        enabled = (val != 0);
    }
    RegCloseKey(hKey);
    return enabled;
}

static BOOL CALLBACK enum_taskbars_proc(HWND hwnd, LPARAM lParam) {
    DiscoveredTaskbars *dt = (DiscoveredTaskbars *)lParam;
    if (dt->count >= MAX_TASKBARS) return FALSE;

    wchar_t cls[64];
    if (GetClassNameW(hwnd, cls, 64) <= 0) return TRUE;

    bool visible = (IsWindowVisible(hwnd) != FALSE);
    if (wcscmp(cls, L"Shell_TrayWnd") == 0) {
        if (!visible) return TRUE;
        dt->handles[dt->count] = hwnd;
        dt->is_primary[dt->count] = true;
        dt->count++;
    } else if (wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0) {
        if (!visible) {
            if (!dt->allow_hidden_secondary) return TRUE;
            RECT tr;
            if (!GetWindowRect(hwnd, &tr) || tr.right <= tr.left || tr.bottom <= tr.top) return TRUE;
        }
        dt->handles[dt->count] = hwnd;
        dt->is_primary[dt->count] = false;
        dt->count++;
    }
    return TRUE;
}

static void refresh_all_taskbars(void) {
    memset(&g_cachedMons, 0, sizeof(g_cachedMons));
    EnumDisplayMonitors(NULL, NULL, collect_mon_bounds_proc, (LPARAM)&g_cachedMons);

    g_cachedAllowHiddenSec = (detect_is_windows_11() && is_secondary_taskbar_enabled_in_prefs());

    DiscoveredTaskbars dt;
    memset(&dt, 0, sizeof(dt));
    dt.allow_hidden_secondary = g_cachedAllowHiddenSec;
    EnumWindows(enum_taskbars_proc, (LPARAM)&dt);

    TaskbarState next_states[MAX_TASKBARS];
    ShrinkTrack next_shrink[MAX_TASKBARS];
    int next_count = 0;
    memset(next_states, 0, sizeof(next_states));
    memset(next_shrink, 0, sizeof(next_shrink));

    for (int pass = 0; pass < 2; pass++) {
        bool want_primary = (pass == 0);
        for (int i = 0; i < dt.count && next_count < MAX_TASKBARS; i++) {
            if (dt.is_primary[i] != want_primary) continue;

            int old_idx = -1;
            for (int k = 0; k < g_taskbarCount; k++) {
                if (g_taskbars[k].info.handle == dt.handles[i]) {
                    old_idx = k;
                    break;
                }
            }
            HMONITOR prev_mon = (old_idx >= 0) ? g_taskbars[old_idx].info.monitor : NULL;
            int full_th = (old_idx >= 0) ? g_taskbars[old_idx].full_thickness : 0;
            TaskbarInfo info;
            if (init_single_taskbar_info(dt.handles[i], dt.is_primary[i], &g_cachedMons, prev_mon, &full_th, &info)) {
                next_states[next_count].info = info;
                next_states[next_count].full_thickness = full_th;
                if (old_idx >= 0) {
                    next_states[next_count].hiding_windows = g_taskbars[old_idx].hiding_windows;
                    next_states[next_count].last_fg = g_taskbars[old_idx].last_fg;
                    next_shrink[next_count] = g_shrinkTrack[old_idx];
                }
                next_count++;
            }
        }
    }

    memcpy(g_taskbars, next_states, sizeof(next_states));
    memcpy(g_shrinkTrack, next_shrink, sizeof(next_shrink));
    g_taskbarCount = next_count;
    g_needDiscovery = false;
}

static bool refresh_taskbar_rects_fast(void) {
    if (g_taskbarCount <= 0 || g_cachedMons.count <= 0) return false;
    for (int i = 0; i < g_taskbarCount; i++) {
        HWND h = g_taskbars[i].info.handle;
        bool visible = (IsWindowVisible(h) != FALSE);
        if (!IsWindow(h) || (!visible && !(g_cachedAllowHiddenSec && !g_taskbars[i].info.is_primary))) {
            return false;
        }
        TaskbarInfo updated;
        if (!init_single_taskbar_info(h, g_taskbars[i].info.is_primary, &g_cachedMons,
                                      g_taskbars[i].info.monitor, &g_taskbars[i].full_thickness, &updated)) {
            return false;
        }
        g_taskbars[i].info = updated;
    }
    return true;
}

static const wchar_t *find_substr_ci_w(const wchar_t *haystack, const wchar_t *needle) {
    if (!haystack || !needle || !*needle) return NULL;
    size_t nlen = wcslen(needle);
    for (const wchar_t *p = haystack; *p; p++) {
        if (_wcsnicmp(p, needle, nlen) == 0) return p;
    }
    return NULL;
}

static double read_edid_from_reg(const wchar_t *model, int modelLen, const wchar_t *inst, int instLen) {
    if (!model || modelLen <= 0 || !inst || instLen <= 0) return 0.0;
    wchar_t regPath[512];
    _snwprintf(regPath, 512,
               L"SYSTEM\\CurrentControlSet\\Enum\\DISPLAY\\%.*ls\\%.*ls\\Device Parameters",
               modelLen, model, instLen, inst);
    regPath[511] = L'\0';

    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, regPath, 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return 0.0;
    }

    DWORD edidSize = 0;
    DWORD regType = 0;
    LONG rc = RegQueryValueExW(hKey, L"EDID", NULL, &regType, NULL, &edidSize);
    BYTE stackEdid[512];
    BYTE *edid = stackEdid;
    if (rc == ERROR_SUCCESS && regType == REG_BINARY && edidSize >= 128 && edidSize <= 4096) {
        if (edidSize > sizeof(stackEdid)) {
            edid = (BYTE *)malloc(edidSize);
            if (!edid) {
                RegCloseKey(hKey);
                return 0.0;
            }
        }
        rc = RegQueryValueExW(hKey, L"EDID", NULL, &regType, edid, &edidSize);
    } else {
        edidSize = 0;
    }
    RegCloseKey(hKey);

    if (rc != ERROR_SUCCESS || regType != REG_BINARY || edidSize < 128) {
        if (edid != stackEdid) free(edid);
        return 0.0;
    }

    double wMm = 0.0, hMm = 0.0;
    if (edid[54] != 0 || edid[55] != 0) {
        int dw = (int)edid[66] | (((int)edid[68] & 0xF0) << 4);
        int dh = (int)edid[67] | (((int)edid[68] & 0x0F) << 8);
        if (dw >= 100 && dh >= 60 && dw <= 3000 && dh <= 2000) {
            wMm = (double)dw;
            hMm = (double)dh;
        }
    }
    if (wMm <= 0.0 && edid[21] > 0 && edid[22] > 0) {
        wMm = (double)edid[21] * 10.0;
        hMm = (double)edid[22] * 10.0;
    }
    if (edid != stackEdid) free(edid);

    if (wMm > 0.0 && hMm > 0.0) {
        return sqrt(wMm * wMm + hMm * hMm) / 25.4;
    }
    return 0.0;
}

static double read_edid_from_driver(const wchar_t *model, int modelLen, const wchar_t *driverVal) {
    if (!model || modelLen <= 0 || !driverVal || !*driverVal) return 0.0;
    wchar_t modelPath[256];
    _snwprintf(modelPath, 256, L"SYSTEM\\CurrentControlSet\\Enum\\DISPLAY\\%.*ls", modelLen, model);
    modelPath[255] = L'\0';

    HKEY hModelKey = NULL;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, modelPath, 0, KEY_READ, &hModelKey) != ERROR_SUCCESS) {
        return 0.0;
    }

    double diag = 0.0;
    for (DWORD subIdx = 0; ; subIdx++) {
        wchar_t instName[256];
        DWORD instLen = 256;
        if (RegEnumKeyExW(hModelKey, subIdx, instName, &instLen, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) {
            break;
        }
        HKEY hInstKey = NULL;
        if (RegOpenKeyExW(hModelKey, instName, 0, KEY_READ, &hInstKey) == ERROR_SUCCESS) {
            wchar_t regDriver[256];
            memset(regDriver, 0, sizeof(regDriver));
            DWORD cb = sizeof(regDriver) - sizeof(wchar_t);
            DWORD type = 0;
            if (RegQueryValueExW(hInstKey, L"Driver", NULL, &type, (LPBYTE)regDriver, &cb) == ERROR_SUCCESS &&
                type == REG_SZ) {
                regDriver[cb / sizeof(wchar_t)] = L'\0';
                if (_wcsicmp(regDriver, driverVal) == 0) {
                    diag = read_edid_from_reg(model, modelLen, instName, (int)wcslen(instName));
                }
            }
            RegCloseKey(hInstKey);
            if (diag > 0.0) break;
        }
    }
    RegCloseKey(hModelKey);
    return diag;
}

static double read_edid_diagonal_inches(const wchar_t *display_device_name) {
    if (!display_device_name || !*display_device_name) return 0.0;

    static const DWORD enumFlags[2] = { EDD_GET_DEVICE_INTERFACE_NAME, 0 };
    for (int pass = 0; pass < 2; pass++) {
        DISPLAY_DEVICEW dd;
        for (DWORD idx = 0; ; idx++) {
            memset(&dd, 0, sizeof(dd));
            dd.cb = sizeof(dd);
            if (!EnumDisplayDevicesW(display_device_name, idx, &dd, enumFlags[pass])) break;
            if (!(dd.StateFlags & DISPLAY_DEVICE_ACTIVE)) continue;

            const wchar_t *p = NULL;
            wchar_t sep = L'#';
            if (pass == 0) {
                p = find_substr_ci_w(dd.DeviceID, L"DISPLAY#");
                if (p) { p += 8; sep = L'#'; }
            } else {
                p = find_substr_ci_w(dd.DeviceID, L"MONITOR\\");
                if (p) { p += 8; sep = L'\\'; }
            }
            if (!p) continue;

            const wchar_t *sep1 = wcschr(p, sep);
            if (!sep1 || sep1 == p) continue;
            const wchar_t *inst = sep1 + 1;
            double diag = 0.0;
            if (pass == 0) {
                const wchar_t *sep2 = wcschr(inst, sep);
                int instLen = sep2 ? (int)(sep2 - inst) : (int)wcslen(inst);
                if (instLen > 0) {
                    diag = read_edid_from_reg(p, (int)(sep1 - p), inst, instLen);
                }
            } else {
                diag = read_edid_from_driver(p, (int)(sep1 - p), inst);
            }
            if (diag > 0.0) return diag;
        }
    }
    return 0.0;
}

double taskbar_engine_measure_device_diagonal_inches(const wchar_t *display_device_name) {
    if (!display_device_name || !*display_device_name) return 0.0;

    double diag = read_edid_diagonal_inches(display_device_name);
    if (diag > 0.0) return diag;

    HDC hdc = CreateDCW(L"DISPLAY", display_device_name, NULL, NULL);
    if (!hdc) return 0.0;
    int wMm = GetDeviceCaps(hdc, HORZSIZE);
    int hMm = GetDeviceCaps(hdc, VERTSIZE);
    DeleteDC(hdc);
    if (wMm <= 0 || hMm <= 0) return 0.0;
    return sqrt((double)wMm * (double)wMm + (double)hMm * (double)hMm) / 25.4;
}

static double get_monitor_diagonal_inches(HMONITOR hMon) {
    MONITORINFOEXW mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    if (!hMon || !GetMonitorInfoW(hMon, (LPMONITORINFO)&mi)) return 0.0;

    double customDiag = brightness_get_custom_diagonal_for_device(mi.szDevice);
    if (customDiag > 0.0) return customDiag;

    return taskbar_engine_measure_device_diagonal_inches(mi.szDevice);
}

static double get_primary_display_diagonal_inches(void) {
    if (g_hasPrimaryDiagCache) return g_cachedPrimaryDiagonal;
    POINT zero = { 0, 0 };
    HMONITOR hPri = MonitorFromPoint(zero, MONITOR_DEFAULTTOPRIMARY);
    g_cachedPrimaryDiagonal = get_monitor_diagonal_inches(hPri);
    g_hasPrimaryDiagCache = true;
    return g_cachedPrimaryDiagonal;
}

static BOOL CALLBACK enum_monitors_diag(HMONITOR hMon, HDC hdcMon, LPRECT lprc, LPARAM dwData) {
    (void)hdcMon; (void)lprc;
    double *pMax = (double *)dwData;
    double diagInches = get_monitor_diagonal_inches(hMon);
    if (diagInches > *pMax) *pMax = diagInches;
    return TRUE;
}

static double get_max_display_diagonal_inches(void) {
    if (g_hasMaxDiagCache) return g_cachedMaxDiagonal;
    double maxDiag = 0.0;
    EnumDisplayMonitors(NULL, NULL, enum_monitors_diag, (LPARAM)&maxDiag);
    g_cachedMaxDiagonal = maxDiag;
    g_hasMaxDiagCache = true;
    return g_cachedMaxDiagonal;
}

double taskbar_engine_get_detected_diagonal_inches(LargeScreenDetectionMode mode) {
    return (mode == SCREEN_DETECTION_ANY) ?
        get_max_display_diagonal_inches() : get_primary_display_diagonal_inches();
}

static bool is_shell_experience_process(HWND hwnd) {
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (!pid) return false;

    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) return false;

    wchar_t path[MAX_PATH];
    DWORD len = MAX_PATH;
    bool match = false;
    if (QueryFullProcessImageNameW(hProc, 0, path, &len)) {
        const wchar_t *base = wcsrchr(path, L'\\');
        base = base ? (base + 1) : path;
        if (_wcsicmp(base, L"StartMenuExperienceHost.exe") == 0 ||
            _wcsicmp(base, L"SearchHost.exe") == 0 ||
            _wcsicmp(base, L"SearchApp.exe") == 0 ||
            _wcsicmp(base, L"ShellExperienceHost.exe") == 0 ||
            _wcsicmp(base, L"ShellHost.exe") == 0) {
            match = true;
        }
    }
    CloseHandle(hProc);
    return match;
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
           wcscmp(cls, L"Xaml_WindowedPopupClass") == 0 ||
           wcscmp(cls, L"TopLevelWindowForOverflowXamlIsland") == 0 ||
           wcscmp(cls, L"Shell_InputSwitchTopLevelWindow") == 0 ||
           wcscmp(cls, L"PopupHost") == 0 ||
           wcscmp(cls, L"Shell_LightDismissOverlay") == 0 ||
           wcscmp(cls, L"Windows.UI.Composition.DesktopWindowContentBridge") == 0 ||
           wcscmp(cls, L"Windows.UI.Input.InputSite.WindowClass") == 0 ||
           wcscmp(cls, L"StartMenuExperienceHost") == 0 ||
           wcscmp(cls, L"MultitaskingViewFrame") == 0 ||
           wcscmp(cls, L"TaskSwitcherWnd") == 0 ||
           wcscmp(cls, L"#32768") == 0 ||
           wcscmp(cls, L"#32771") == 0 ||
           wcscmp(cls, L"NotifyIconOverflowWindow") == 0 ||
           wcscmp(cls, L"ForegroundStaging") == 0 ||
           wcscmp(cls, L"DV2ControlHost") == 0 ||
           wcscmp(cls, FLYOUT_WND_CLASS) == 0 ||
           wcscmp(cls, SUBMENU_WND_CLASS) == 0;
}

static bool is_window_invisible(HWND hwnd) {
    if (!IsWindowVisible(hwnd)) return true;
    if (g_pfnDwmGetWindowAttribute) {
        BOOL cloaked = FALSE;
        if (SUCCEEDED(g_pfnDwmGetWindowAttribute(hwnd, 14 /* DWMWA_CLOAKED */, &cloaked, sizeof(cloaked))) && cloaked) {
            return true;
        }
    }
    LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if (ex & WS_EX_LAYERED) {
        BYTE alpha = 255;
        DWORD flags = 0;
        if (GetLayeredWindowAttributes(hwnd, NULL, &alpha, &flags) &&
            (flags & LWA_ALPHA) && alpha == 0) {
            return true;
        }
    }
    return false;
}

static bool is_overlay_or_tool_window(HWND hwnd) {
    LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if (ex & WS_EX_TOOLWINDOW) return true;
    if (ex & WS_EX_TRANSPARENT) return true;
    if ((ex & WS_EX_NOACTIVATE) && !(ex & WS_EX_APPWINDOW)) return true;
    return false;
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

static HMONITOR get_foreground_fullscreen_monitor(HWND fg) {
    if (!fg) return NULL;
    if (is_window_invisible(fg) || IsIconic(fg) || is_overlay_or_tool_window(fg)) return NULL;

    wchar_t cls[128];
    if (GetClassNameW(fg, cls, 128) > 0 && is_ignored_shell_class(cls)) {
        return NULL;
    }

    HMONITOR mon = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
    if (!mon) return NULL;

    LONG_PTR style = GetWindowLongPtrW(fg, GWL_STYLE);
    if ((style & WS_CAPTION) == WS_CAPTION) return NULL;

    WINDOWPLACEMENT wp;
    memset(&wp, 0, sizeof(wp));
    wp.length = sizeof(wp);
    if (GetWindowPlacement(fg, &wp) && wp.showCmd == SW_SHOWMAXIMIZED &&
        (style & WS_THICKFRAME) != 0) {
        return NULL;
    }

    RECT rect;
    if (!get_effective_window_rect(fg, &rect, NULL)) return NULL;

    MONITORINFO mi;
    memset(&mi, 0, sizeof(MONITORINFO));
    mi.cbSize = sizeof(MONITORINFO);
    if (!GetMonitorInfoW(mon, &mi)) return NULL;

    if (rect.left <= mi.rcMonitor.left &&
        rect.top <= mi.rcMonitor.top &&
        rect.right >= mi.rcMonitor.right &&
        rect.bottom >= mi.rcMonitor.bottom) {
        return mon;
    }
    return NULL;
}

bool taskbar_is_foreground_fullscreen(void) {
    return get_foreground_fullscreen_monitor(GetForegroundWindow()) != NULL;
}

static bool is_active_popup_window(HWND wnd, DWORD shellPid) {
    if (!wnd) return false;
    wchar_t cls[128];
    if (GetClassNameW(wnd, cls, 128) <= 0) return false;

    if (wcscmp(cls, L"TopLevelWindowForOverflowXamlIsland") == 0 ||
        wcscmp(cls, L"NotifyIconOverflowWindow") == 0 ||
        wcscmp(cls, L"TaskListThumbnailWnd") == 0 ||
        wcscmp(cls, L"Shell_InputSwitchTopLevelWindow") == 0 ||
        wcscmp(cls, FLYOUT_WND_CLASS) == 0 ||
        wcscmp(cls, SUBMENU_WND_CLASS) == 0) {
        return true;
    }

    if (wcscmp(cls, L"#32768") == 0 ||
        wcscmp(cls, L"Xaml_WindowedPopupClass") == 0 ||
        wcscmp(cls, L"PopupHost") == 0) {
        if (shellPid != 0) {
            DWORD pid = 0;
            GetWindowThreadProcessId(wnd, &pid);
            if (pid == shellPid) return true;
        }
        return false;
    }

    if (wcscmp(cls, L"Windows.UI.Core.CoreWindow") == 0) {
        return is_shell_experience_process(wnd);
    }

    return false;
}

static bool is_taskbar_interaction_active(HWND fg, POINT cursorPt, bool hasCursor) {
    /* 1. Our own flyout or submenu is open */
    HWND hFly = FindWindowW(FLYOUT_WND_CLASS, NULL);
    if (hFly && IsWindowVisible(hFly)) return true;
    HWND hSub = FindWindowW(SUBMENU_WND_CLASS, NULL);
    if (hSub && IsWindowVisible(hSub)) return true;

    HWND hMain = get_main_taskbar_handle();
    DWORD shellPid = 0;
    if (hMain) {
        GetWindowThreadProcessId(hMain, &shellPid);
    }

    /* 2. Classic Win32 modal menu active on any taskbar thread */
    for (int i = 0; i < g_taskbarCount; i++) {
        DWORD tid = GetWindowThreadProcessId(g_taskbars[i].info.handle, NULL);
        if (tid) {
            GUITHREADINFO gti;
            memset(&gti, 0, sizeof(gti));
            gti.cbSize = sizeof(gti);
            if (GetGUIThreadInfo(tid, &gti) &&
                (gti.flags & (GUI_INMENUMODE | GUI_POPUPMENUMODE | GUI_SYSTEMMENUMODE))) {
                return true;
            }
        }
    }

    /* 3. Visible classic Win32 popup menu (#32768) owned by Explorer or spawned right after tray hover */
    bool recentHover = (g_lastHoverOrMenuTick != 0 && (GetTickCount64() - g_lastHoverOrMenuTick) < 1500ULL);
    HWND hMenu = NULL;
    while ((hMenu = FindWindowExW(NULL, hMenu, L"#32768", NULL)) != NULL) {
        if (!is_window_invisible(hMenu)) {
            if (shellPid == 0) return true;
            DWORD menuPid = 0;
            GetWindowThreadProcessId(hMenu, &menuPid);
            if (menuPid == shellPid) {
                return true;
            }
            if (recentHover) {
                RECT mr;
                if (GetWindowRect(hMenu, &mr)) {
                    for (int i = 0; i < g_taskbarCount; i++) {
                        if (!g_taskbars[i].info.is_show) continue;
                        RECT tr = g_taskbars[i].info.rect;
                        const int pad = 64;
                        if (mr.right >= tr.left - pad && mr.left <= tr.right + pad &&
                            mr.bottom >= tr.top - pad && mr.top <= tr.bottom + pad) {
                            return true;
                        }
                    }
                }
            }
        }
    }

    /* 4. Foreground window is a Win11 XAML taskbar menu, tray overflow, or Start/Quick Settings */
    if (fg && is_active_popup_window(fg, shellPid)) {
        return true;
    }

    /* 5. Cursor is directly over a taskbar popup, thumbnail, or shell flyout */
    if (hasCursor) {
        HWND over = WindowFromPoint(cursorPt);
        HWND root = over ? GetAncestor(over, GA_ROOT) : NULL;
        if (root && is_active_popup_window(root, shellPid)) {
            return true;
        }
    }

    return false;
}

static TaskbarBehavior check_if_mouse_over(const TaskbarInfo *tb, const AppSettings *settings,
                                           HMONITOR fullscreenMon, POINT pt, bool hasCursor) {
    if (settings->hide_taskbar_when_fullscreen && fullscreenMon == tb->monitor) {
        return TASKBAR_BEHAVIOR_PENDING;
    }
    if (!hasCursor) return TASKBAR_BEHAVIOR_PENDING;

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
            DWORD tbPid = 0, moPid = 0;
            GetWindowThreadProcessId(tb->handle, &tbPid);
            GetWindowThreadProcessId(mouseOver, &moPid);
            if (tbPid != 0 && moPid == tbPid) {
                wchar_t cls[64];
                if (GetClassNameW(mouseOver, cls, 64) > 0 &&
                    wcscmp(cls, L"Progman") != 0 && wcscmp(cls, L"WorkerW") != 0) {
                    return TASKBAR_BEHAVIOR_DO_NOTHING;
                }
            }
        }
    }

    wchar_t cls[64];
    if (GetClassNameW(mouseOver, cls, 64) > 0 && wcscmp(cls, L"TaskListThumbnailWnd") == 0) {
        if (MonitorFromWindow(mouseOver, MONITOR_DEFAULTTONEAREST) == tb->monitor) {
            return TASKBAR_BEHAVIOR_SHOW;
        }
    }

    return TASKBAR_BEHAVIOR_PENDING;
}

static bool rects_intersect_strict(const RECT *a, const RECT *b) {
    return a->bottom > b->top &&
           a->top < b->bottom &&
           a->left < b->right &&
           a->right > b->left;
}

bool taskbar_rect_or_zoom_obscures_taskbar(const TaskbarInfo *tb, const RECT *win_rect,
                                          HMONITOR win_mon, bool is_zoomed) {
    if (!tb || !win_rect) return false;
    if (is_zoomed && win_mon != tb->monitor) return false;
    if (rects_intersect_strict(win_rect, &tb->rect)) return true;
    if (is_zoomed && win_mon == tb->monitor) return true;
    return false;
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

bool taskbar_window_passes_filter(const AppSettings *settings, const char *exe_name, const wchar_t *class_name) {
    if (!settings || settings->taskbar_filter_mode == 0 || settings->taskbar_filter_count <= 0) {
        return true;
    }
    char cls_utf8[128];
    cls_utf8[0] = '\0';
    if (class_name && class_name[0]) {
        WideCharToMultiByte(CP_UTF8, 0, class_name, -1, cls_utf8, (int)sizeof(cls_utf8), NULL, NULL);
    }
    bool matched = false;
    for (int i = 0; i < settings->taskbar_filter_count && i < MAX_TASKBAR_FILTER_APPS; i++) {
        const char *entry = settings->taskbar_filter_apps[i];
        if (!entry[0]) continue;
        if (exe_name && exe_name[0] && _stricmp(entry, exe_name) == 0) {
            matched = true;
            break;
        }
        if (cls_utf8[0] && _stricmp(entry, cls_utf8) == 0) {
            matched = true;
            break;
        }
    }
    /* mode 1 = Blacklist (ignore matched), mode 2 = Whitelist (only react to matched) */
    return (settings->taskbar_filter_mode == 1) ? !matched : matched;
}

static bool window_passes_taskbar_filter(const AppSettings *settings, HWND hwnd, const wchar_t *cls) {
    if (!settings || settings->taskbar_filter_mode == 0 || settings->taskbar_filter_count <= 0) {
        return true;
    }
    char exe_utf8[128];
    exe_utf8[0] = '\0';
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != 0) {
        HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (hProc) {
            wchar_t path[MAX_PATH];
            DWORD sz = MAX_PATH;
            if (QueryFullProcessImageNameW(hProc, 0, path, &sz)) {
                const wchar_t *base = wcsrchr(path, L'\\');
                base = base ? (base + 1) : path;
                WideCharToMultiByte(CP_UTF8, 0, base, -1, exe_utf8, (int)sizeof(exe_utf8), NULL, NULL);
            }
            CloseHandle(hProc);
        }
    }
    return taskbar_window_passes_filter(settings, exe_utf8, cls);
}

static HWND g_perMonHidden[MAX_TASKBARS];
static int g_perMonHiddenCount = 0;

static void per_mon_set_hidden(HWND h, bool hide) {
    if (!h || !IsWindow(h)) return;
    int idx = -1;
    for (int i = 0; i < g_perMonHiddenCount; i++) {
        if (g_perMonHidden[i] == h) { idx = i; break; }
    }
    if (hide) {
        if (idx < 0 && g_perMonHiddenCount < MAX_TASKBARS) {
            g_perMonHidden[g_perMonHiddenCount++] = h;
        }
        if (IsWindowVisible(h)) {
            ShowWindow(h, SW_HIDE);
        }
    } else if (idx >= 0) {
        ShowWindow(h, SW_SHOWNOACTIVATE);
        g_perMonHidden[idx] = g_perMonHidden[--g_perMonHiddenCount];
    }
}

static void restore_all_per_mon_hidden(void) {
    for (int i = 0; i < g_perMonHiddenCount; i++) {
        if (g_perMonHidden[i] && IsWindow(g_perMonHidden[i])) {
            ShowWindow(g_perMonHidden[i], SW_SHOWNOACTIVATE);
        }
    }
    g_perMonHiddenCount = 0;
}

static bool check_if_window_should_hide_taskbar(const TaskbarInfo *tb, HWND hwnd, const AppSettings *settings) {
    if (!hwnd || hwnd == tb->handle || is_window_invisible(hwnd) || IsIconic(hwnd)) return false;

    wchar_t cls[128];
    if (GetClassNameW(hwnd, cls, 128) > 0 && is_ignored_shell_class(cls)) return false;
    if (is_overlay_or_tool_window(hwnd)) return false;
    if (!window_passes_taskbar_filter(settings, hwnd, cls)) return false;

    HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    bool is_zoomed = (IsZoomed(hwnd) != FALSE);
    if (mon != tb->monitor && is_zoomed) return false;

    RECT rect;
    bool had_frame = false;
    if (!get_effective_window_rect(hwnd, &rect, &had_frame)) return false;
    if (!had_frame && mon != tb->monitor) return false;

    if (!taskbar_rect_or_zoom_obscures_taskbar(tb, &rect, mon, is_zoomed)) return false;
    if (!is_zoomed && !area_compare(&rect, tb->monitor)) return false;

    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0) return false;

    return true;
}

typedef struct {
    VisibleWinInfo items[MAX_ENUM_WINDOWS];
    int count;
    HWND fg;
    const AppSettings *settings;
} VisibleWinList;

static BOOL CALLBACK enum_visible_windows_proc(HWND hwnd, LPARAM lParam) {
    VisibleWinList *list = (VisibleWinList *)lParam;
    if (list->count >= MAX_ENUM_WINDOWS) return FALSE;
    if (is_window_invisible(hwnd) || IsIconic(hwnd)) return TRUE;

    wchar_t cls[128];
    if (GetClassNameW(hwnd, cls, 128) <= 0) return TRUE;
    if (is_ignored_shell_class(cls)) return TRUE;

    if (is_overlay_or_tool_window(hwnd)) return TRUE;
    if (!window_passes_taskbar_filter(list->settings, hwnd, cls)) return TRUE;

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
    v->had_frame = had_frame;
    return TRUE;
}

static bool has_live_stack_obscurer(TaskbarState *st, const AppSettings *settings) {
    int writeIdx = 0;
    for (int i = 0; i < st->hiding_windows.count; i++) {
        HWND h = st->hiding_windows.items[i];
        if (IsWindow(h) && check_if_window_should_hide_taskbar(&st->info, h, settings)) {
            st->hiding_windows.items[writeIdx++] = h;
        }
    }
    st->hiding_windows.count = writeIdx;
    return st->hiding_windows.count > 0;
}

/* Fast O(1) obscurer check before resorting to EnumWindows */
static bool evaluate_fast_obscured(TaskbarState *st, HWND fg, const AppSettings *settings) {
    const TaskbarInfo *tb = &st->info;

    if (fg && fg != tb->handle && !is_window_invisible(fg) && !IsIconic(fg) && !is_overlay_or_tool_window(fg)) {
        HMONITOR fgMon = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
        if (fgMon == tb->monitor) {
            RECT fgRect;
            bool is_zoomed = (IsZoomed(fg) != FALSE);
            if (get_effective_window_rect(fg, &fgRect, NULL) &&
                taskbar_rect_or_zoom_obscures_taskbar(tb, &fgRect, fgMon, is_zoomed)) {
                DWORD pid = 0;
                GetWindowThreadProcessId(fg, &pid);
                if (pid != 0) {
                    wchar_t cls[128];
                    if (GetClassNameW(fg, cls, 128) > 0 && !is_ignored_shell_class(cls) &&
                        window_passes_taskbar_filter(settings, fg, cls)) {
                        if (!stack_contains(&st->hiding_windows, fg) &&
                            (is_zoomed || area_compare(&fgRect, fgMon))) {
                            stack_push(&st->hiding_windows, fg);
                        }
                        st->last_fg = fg;
                        return true;
                    }
                }
            }
            st->last_fg = fg;
        }
    } else if (fg == tb->handle) {
        st->last_fg = fg;
    }

    return has_live_stack_obscurer(st, settings);
}

static bool evaluate_enum_obscured(TaskbarState *st, const VisibleWinList *wins) {
    const TaskbarInfo *tb = &st->info;
    HWND fg = wins->fg;

    for (int i = 0; i < wins->count; i++) {
        const VisibleWinInfo *v = &wins->items[i];
        if (v->is_zoomed && v->monitor != tb->monitor) continue;
        if (!v->had_frame && v->monitor != tb->monitor) continue;
        if (!taskbar_rect_or_zoom_obscures_taskbar(tb, &v->rect, v->monitor, v->is_zoomed)) continue;
        if (v->hwnd == fg || v->is_zoomed || area_compare(&v->rect, tb->monitor)) {
            if (!stack_contains(&st->hiding_windows, v->hwnd) &&
                (v->is_zoomed || area_compare(&v->rect, tb->monitor))) {
                stack_push(&st->hiding_windows, v->hwnd);
            }
            return true;
        }
    }

    return false;
}

TaskbarMultiAction taskbar_decide_multi_action(const TaskbarInfo *taskbars, const bool *want_show,
                                               const bool *mouse_hover, int count,
                                               HMONITOR preferred_monitor) {
    TaskbarMultiAction act;
    memset(&act, 0, sizeof(act));
    if (!taskbars || !want_show || !mouse_hover || count <= 0) return act;
    if (count > MAX_TASKBARS) count = MAX_TASKBARS;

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

bool taskbar_should_dispatch_action(TaskbarDispatchLatch *latch, const TaskbarInfo *taskbars,
                                    const bool *want_show, const bool *mouse_hover,
                                    int count, const TaskbarMultiAction *act, ULONGLONG now) {
    if (!latch || !taskbars || !want_show || !mouse_hover || !act || count <= 0) return false;
    if (count > MAX_TASKBARS) count = MAX_TASKBARS;

    bool any_hover = false;
    bool any_currently_shown = false;
    unsigned int mask = 0;
    for (int i = 0; i < count; i++) {
        if (mouse_hover[i]) any_hover = true;
        if (taskbars[i].is_show) any_currently_shown = true;
        if (want_show[i]) mask |= (1U << i);
    }

    if (any_hover) {
        latch->valid = true;
        latch->last_kind = 0;
        latch->last_monitor = NULL;
        latch->want_mask = mask;
        latch->tb_count = count;
        latch->attempts = 0;
        latch->saw_settled = true;
        return false;
    }

    int kind = act->send_show ? 1 : (act->send_hide ? 2 : 0);
    HMONITOR mon = act->send_show ? act->show_monitor : NULL;

    if (kind == 0) {
        if (!latch->valid || latch->last_kind != 0 || latch->want_mask != mask || latch->tb_count != count) {
            latch->valid = true;
            latch->last_kind = 0;
            latch->last_monitor = NULL;
            latch->want_mask = mask;
            latch->tb_count = count;
            latch->attempts = 0;
            latch->saw_settled = true;
        }
        return false;
    }

    bool target_shown = false;
    if (kind == 1 && mon) {
        for (int i = 0; i < count; i++) {
            if (taskbars[i].monitor == mon && taskbars[i].is_show) {
                target_shown = true;
                break;
            }
        }
    }
    bool settled_now = (kind == 1) ? target_shown : (!any_currently_shown);

    bool same_request = (latch->valid &&
                         latch->last_kind == kind &&
                         latch->last_monitor == mon &&
                         latch->want_mask == mask &&
                         latch->tb_count == count);

    if (!same_request) {
        latch->valid = true;
        latch->last_kind = kind;
        latch->last_monitor = mon;
        latch->want_mask = mask;
        latch->tb_count = count;
        latch->last_send_tick = now;
        latch->attempts = 1;
        /* Wait until Explorer has time to react before marking a transition settled */
        latch->saw_settled = false;
        return true;
    }

    if (settled_now && (now - latch->last_send_tick) >= 150ULL) {
        latch->saw_settled = true;
    }

    /* Avoid flickering when Explorer auto-hides a secondary bar on Win11 without a state change */
    if (latch->saw_settled) {
        return false;
    }

    if (latch->attempts < 2 && (now - latch->last_send_tick) >= RETRY_SETTLE_MS) {
        latch->last_send_tick = now;
        latch->attempts++;
        return true;
    }

    return false;
}

Win11AppBarAction taskbar_decide_win11_appbar_action(const bool *want_show, const bool *mouse_hover,
                                                   int count, bool any_tb_fullscreen,
                                                   bool is_currently_autohide, bool grace_active) {
    if (!want_show || !mouse_hover || count <= 0) return WIN11_APPBAR_NONE;
    if (count > MAX_TASKBARS) count = MAX_TASKBARS;

    if (any_tb_fullscreen) {
        return is_currently_autohide ? WIN11_APPBAR_NONE : WIN11_APPBAR_AUTOHIDE;
    }

    bool any_hover = false;
    bool all_want_show = true;
    for (int i = 0; i < count; i++) {
        if (mouse_hover[i]) any_hover = true;
        if (!want_show[i]) all_want_show = false;
    }

    if (any_hover) {
        return WIN11_APPBAR_NONE;
    }

    if (all_want_show) {
        return is_currently_autohide ? WIN11_APPBAR_SHOW_ALL : WIN11_APPBAR_NONE;
    }

    if (grace_active && !is_currently_autohide) {
        return WIN11_APPBAR_NONE;
    }

    return is_currently_autohide ? WIN11_APPBAR_NONE : WIN11_APPBAR_AUTOHIDE;
}

void taskbar_engine_tick(const AppSettings *settings) {
    if (!settings || settings->auto_mode != AUTO_MODE_AUTO) {
        g_fastTickRequested = false;
        return;
    }

    g_fastTickRequested = false;
    ULONGLONG now = GetTickCount64();

    /* 1. Large-screen override check */
    if (!settings->disable_large_screen_override) {
        double currentDiag = taskbar_engine_get_detected_diagonal_inches(settings->detection_mode);
        if (currentDiag > settings->large_screen_threshold) {
            HWND h = get_main_taskbar_handle();
            if (h) cancel_autohide(h);
            g_taskbarCount = 0;
            g_lastAutoHideChecked = false;
            g_dispatchLatch.valid = false;
            g_wasFullscreenPaused = false;
            return;
        }
    }

    /* 2. Discover taskbars only when needed; otherwise fast-refresh rects */
    bool periodic_safety = (g_timerCount % 40 == 0);
    if (g_needDiscovery || g_taskbarCount == 0 || periodic_safety || !refresh_taskbar_rects_fast()) {
        refresh_all_taskbars();
    }

    HWND fg = GetForegroundWindow();
    HMONITOR fullscreenMon = settings->hide_taskbar_when_fullscreen
        ? get_foreground_fullscreen_monitor(fg)
        : NULL;

    bool any_tb_fullscreen = false;
    if (fullscreenMon) {
        for (int i = 0; i < g_taskbarCount; i++) {
            if (g_taskbars[i].info.monitor == fullscreenMon) {
                any_tb_fullscreen = true;
                break;
            }
        }
        if (!any_tb_fullscreen && get_main_taskbar_monitor() == fullscreenMon) {
            any_tb_fullscreen = true;
        }
    }

    if (any_tb_fullscreen) {
        HWND h = get_main_taskbar_handle();
        if (h) {
            if (detect_is_windows_11()) {
                /* Keep ABS_AUTOHIDE on Win11 to avoid work-area resizes over borderless fullscreen */
                set_autohide(h);
                g_lastAppBarSetTick = now;
                g_lastAppBarWantAutoHide = true;
                bool any_shown = false;
                for (int i = 0; i < g_taskbarCount; i++) {
                    if (g_taskbars[i].info.is_show) {
                        any_shown = true;
                        break;
                    }
                }
                if (!g_wasFullscreenPaused ||
                    (any_shown && (now - g_lastFullscreenHideTick) >= RETRY_SETTLE_MS)) {
                    PostMessageW(h, TRAY_BAR_FLAG, 0, 0);
                    g_lastFullscreenHideTick = now;
                }
            } else {
                cancel_autohide(h);
                g_lastAutoHideChecked = false;
            }
        }
        g_dispatchLatch.valid = false;
        g_wasFullscreenPaused = true;
        g_timerCount = (g_timerCount + 1) % 7200;
        return;
    } else if (!detect_is_windows_11() && (g_wasFullscreenPaused || !g_lastAutoHideChecked || periodic_safety)) {
        HWND h = get_main_taskbar_handle();
        if (h) set_autohide(h);
        g_wasFullscreenPaused = false;
        g_lastAutoHideChecked = true;
    } else {
        g_wasFullscreenPaused = false;
    }

    if (g_taskbarCount > 0) {
        POINT cursorPt = { 0, 0 };
        bool hasCursor = (GetCursorPos(&cursorPt) != FALSE);

        bool any_currently_shown = false;
        for (int i = 0; i < g_taskbarCount; i++) {
            if (g_taskbars[i].info.is_show) {
                any_currently_shown = true;
                break;
            }
        }

        /* 3. Short-circuit while a taskbar menu / XAML popup / flyout is open */
        if (any_currently_shown && is_taskbar_interaction_active(fg, cursorPt, hasCursor)) {
            g_lastHoverOrMenuTick = now;
            g_dispatchLatch.valid = false;
            g_fastTickRequested = true;
            g_timerCount = (g_timerCount + 1) % 7200;
            return;
        }

        TaskbarInfo infos[MAX_TASKBARS];
        bool want_show[MAX_TASKBARS];
        bool mouse_hover[MAX_TASKBARS];
        bool decided[MAX_TASKBARS];
        bool need_enum = false;
        bool any_hover = false;

        for (int i = 0; i < g_taskbarCount; i++) {
            infos[i] = g_taskbars[i].info;
            want_show[i] = false;
            mouse_hover[i] = false;
            decided[i] = false;

            TaskbarBehavior beh = check_if_mouse_over(&infos[i], settings, fullscreenMon, cursorPt, hasCursor);
            if (beh == TASKBAR_BEHAVIOR_DO_NOTHING) {
                mouse_hover[i] = true;
                want_show[i] = true;
                decided[i] = true;
                any_hover = true;
            } else if (beh == TASKBAR_BEHAVIOR_SHOW) {
                want_show[i] = true;
                decided[i] = true;
                any_hover = true;
            } else if (evaluate_fast_obscured(&g_taskbars[i], fg, settings)) {
                want_show[i] = false;
                decided[i] = true;
            } else {
                need_enum = true;
            }
        }

        if (any_hover) {
            g_lastHoverOrMenuTick = now;
            g_fastTickRequested = true;
        }

        if (need_enum) {
            VisibleWinList *wins = (VisibleWinList *)calloc(1, sizeof(VisibleWinList));
            if (wins) {
                wins->fg = fg;
                wins->settings = settings;
                EnumWindows(enum_visible_windows_proc, (LPARAM)wins);

                for (int i = 0; i < g_taskbarCount; i++) {
                    if (!decided[i]) {
                        bool obscured = evaluate_enum_obscured(&g_taskbars[i], wins);
                        want_show[i] = !obscured;
                    }
                }
                free(wins);
            }
        }

        bool is_win11 = detect_is_windows_11();
        HWND hMain = get_main_taskbar_handle();
        bool grace_active = (g_lastHoverOrMenuTick != 0 && (now - g_lastHoverOrMenuTick) < HIDE_GRACE_MS);

        if (settings->per_monitor_autohide) {
            for (int i = 0; i < g_taskbarCount; i++) {
                bool show_tb = want_show[i] || mouse_hover[i];
                if (!show_tb && grace_active) {
                    g_fastTickRequested = true;
                    continue;
                }
                per_mon_set_hidden(infos[i].handle, !show_tb);
            }
            g_timerCount = (g_timerCount + 1) % 7200;
            return;
        }
        if (g_perMonHiddenCount > 0) {
            restore_all_per_mon_hidden();
        }

        if (is_win11 && hMain) {
            /* Use official ABM_SETSTATE on Win11 so all monitor taskbars show/hide reliably */
            bool cur_autohide = !is_not_autohide(hMain);
            Win11AppBarAction appAct = taskbar_decide_win11_appbar_action(
                want_show, mouse_hover, g_taskbarCount, false, cur_autohide, grace_active);
            if (appAct != WIN11_APPBAR_NONE) {
                bool wantAutoHide = (appAct == WIN11_APPBAR_AUTOHIDE);
                bool allowToggle = (g_lastAppBarSetTick == 0 ||
                                    wantAutoHide != g_lastAppBarWantAutoHide ||
                                    (now - g_lastAppBarSetTick) >= 350ULL);
                if (allowToggle) {
                    if (wantAutoHide) set_autohide(hMain);
                    else cancel_autohide(hMain);
                    g_lastAppBarSetTick = now;
                    g_lastAppBarWantAutoHide = wantAutoHide;
                }
                g_dispatchLatch.valid = false;
                g_fastTickRequested = true;
                g_timerCount = (g_timerCount + 1) % 7200;
                return;
            }
            if (!cur_autohide) {
                g_dispatchLatch.valid = false;
                if (grace_active) g_fastTickRequested = true;
                g_timerCount = (g_timerCount + 1) % 7200;
                return;
            }
        }

        HMONITOR preferred_mon = fg ? MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST) : NULL;
        bool pref_is_clear = false;
        for (int i = 0; i < g_taskbarCount; i++) {
            if (infos[i].monitor == preferred_mon && want_show[i]) {
                pref_is_clear = true;
                break;
            }
        }
        if (!pref_is_clear && hasCursor) {
            preferred_mon = MonitorFromPoint(cursorPt, MONITOR_DEFAULTTONEAREST);
        }

        TaskbarMultiAction act = taskbar_decide_multi_action(infos, want_show, mouse_hover,
                                                             g_taskbarCount, preferred_mon);

        /* 4. Apply grace period before hiding (bridges Win11 floating menu gap) */
        if (act.send_hide && grace_active) {
            act.send_hide = false;
            g_fastTickRequested = true;
        }

        /* 5. Dispatch 0x05D1 on state changes (on Win11 mixed-monitor mode, prevent wrong-monitor linger) */
        if (is_win11 && hMain && act.send_show && g_dispatchLatch.valid &&
            g_dispatchLatch.last_kind == 1 && g_dispatchLatch.last_monitor == act.show_monitor &&
            (now - g_dispatchLatch.last_send_tick) >= 150ULL) {
            bool target_up = false;
            bool wrong_up = false;
            for (int i = 0; i < g_taskbarCount; i++) {
                if (infos[i].monitor == act.show_monitor && infos[i].is_show) target_up = true;
                if (!want_show[i] && infos[i].is_show && !mouse_hover[i]) wrong_up = true;
            }
            if (!target_up && wrong_up && !grace_active) {
                PostMessageW(hMain, TRAY_BAR_FLAG, 0, 0);
                g_dispatchLatch.saw_settled = true;
                g_dispatchLatch.attempts = 2;
                g_timerCount = (g_timerCount + 1) % 7200;
                return;
            }
        }

        if (hMain && taskbar_should_dispatch_action(&g_dispatchLatch, infos, want_show, mouse_hover,
                                                    g_taskbarCount, &act, now)) {
            if (act.send_show) {
                PostMessageW(hMain, TRAY_BAR_FLAG, (WPARAM)1, (LPARAM)act.show_monitor);
                g_fastTickRequested = true;
            } else if (act.send_hide) {
                PostMessageW(hMain, TRAY_BAR_FLAG, 0, 0);
                g_fastTickRequested = true;
            }
        } else if (!g_dispatchLatch.saw_settled && g_dispatchLatch.attempts < 2) {
            g_fastTickRequested = true;
        }
    }

    g_timerCount++;
    if (g_timerCount >= 7200) {
        g_timerCount = 0;
    }
}

void taskbar_engine_restore(bool show_taskbar) {
    restore_all_per_mon_hidden();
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
    memset(&g_dispatchLatch, 0, sizeof(g_dispatchLatch));
    g_lastAutoHideChecked = false;
    g_lastAppBarSetTick = 0;
    g_lastAppBarWantAutoHide = false;
}

void taskbar_engine_stop(const AppSettings *settings) {
    taskbar_engine_restore(settings ? settings->show_taskbar_when_exit : true);
    if (g_hDwmapi && g_ownsDwmapiRef) {
        FreeLibrary(g_hDwmapi);
    }
    g_hDwmapi = NULL;
    g_ownsDwmapiRef = false;
    g_pfnDwmGetWindowAttribute = NULL;

    if (g_hShcore && g_ownsShcoreRef) {
        FreeLibrary(g_hShcore);
    }
    g_hShcore = NULL;
    g_ownsShcoreRef = false;
    g_pfnGetDpiForMonitor = NULL;
}
