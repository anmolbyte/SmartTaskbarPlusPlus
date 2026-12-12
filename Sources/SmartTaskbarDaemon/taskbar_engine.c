#include "taskbar_engine.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <dwmapi.h>

#define TRAY_BAR_FLAG           0x05D1
#define TRAY_TOLERANCE          6
#define MAX_HANDLES             128
#define MAX_STACK               64
#define MAX_ENUM_WINDOWS        128
#define HIDE_GRACE_MS           350ULL
#define MSG_THROTTLE_MS         500ULL
#define FLYOUT_WND_CLASS        L"SmartTaskbar_Brightness_Flyout_Class"
#define SUBMENU_WND_CLASS       L"SmartTaskbar_Submenu_Flyout_Class"

typedef HRESULT (WINAPI *pfnDwmGetWindowAttribute)(HWND, DWORD, PVOID, DWORD);
static pfnDwmGetWindowAttribute g_pfnDwmGetWindowAttribute = NULL;
static HMODULE g_hDwmapi = NULL;
static bool g_ownsDwmapiRef = false;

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
    MonBounds items[MAX_TASKBARS];
    int count;
} MonBoundsList;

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
static MonBoundsList g_cachedMons;

static HandleSet g_nonMouseOverShowHandleSet;
static HandleSet g_nonDesktopShowHandleSet;
static HandleSet g_nonForegroundShowHandleSet;
static HandleSet g_desktopHandleSet;

static double g_cachedPrimaryDiagonal = 0.0;
static double g_cachedMaxDiagonal = 0.0;

static bool g_needDiscovery = true;
static bool g_fastTickRequested = true;
static ULONGLONG g_lastHoverOrMenuTick = 0;
static ULONGLONG g_lastMsgTick = 0;
static int g_lastMsgKind = 0; /* 0 = none, 1 = show, 2 = hide */
static HMONITOR g_lastMsgMonitor = NULL;
static bool g_lastAutoHideChecked = false;
static bool g_wasFullscreenPaused = false;

void taskbar_engine_invalidate_cache(void) {
    g_cachedPrimaryDiagonal = 0.0;
    g_cachedMaxDiagonal = 0.0;
    g_needDiscovery = true;
    g_fastTickRequested = true;
    g_lastMsgKind = 0;
    g_lastMsgTick = 0;
    g_lastMsgMonitor = NULL;
    g_lastAutoHideChecked = false;
    set_clear(&g_nonMouseOverShowHandleSet);
    set_clear(&g_nonDesktopShowHandleSet);
    set_clear(&g_nonForegroundShowHandleSet);
    set_clear(&g_desktopHandleSet);
    for (int i = 0; i < MAX_TASKBARS; i++) {
        stack_clear(&g_taskbars[i].hiding_windows);
        g_taskbars[i].last_fg = NULL;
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

    /* Horizontal taskbars (Bottom / Top) with DPI-safe tolerance */
    if (tbWidth >= tbHeight && abs(tbWidth - monWidth) <= 8 && abs(raw_rect->left - mon_bounds->left) <= 8) {
        if (abs(raw_rect->bottom - mon_bounds->bottom) <= 3 && raw_rect->top >= mon_bounds->top - 3) {
            *out_rect = *raw_rect;
            *out_is_show = true;
            *out_pos = TASKBAR_POS_BOTTOM;
            if (out_inward) *out_inward = tbHeight;
            return true;
        }
        if (abs(raw_rect->top - mon_bounds->top) <= 3 && raw_rect->bottom <= mon_bounds->bottom + 3) {
            *out_rect = *raw_rect;
            *out_is_show = true;
            *out_pos = TASKBAR_POS_TOP;
            if (out_inward) *out_inward = tbHeight;
            return true;
        }
        if (raw_rect->bottom > mon_bounds->bottom + 3 &&
            raw_rect->top >= mon_bounds->bottom - tbHeight &&
            raw_rect->top <= mon_bounds->bottom + 8) {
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
        if (raw_rect->top < mon_bounds->top - 3 &&
            raw_rect->bottom <= mon_bounds->top + tbHeight &&
            raw_rect->bottom >= mon_bounds->top - 8) {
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

    /* Vertical taskbars (Left / Right) */
    if (tbHeight > tbWidth && abs(tbHeight - monHeight) <= 8 && abs(raw_rect->top - mon_bounds->top) <= 8) {
        if (abs(raw_rect->left - mon_bounds->left) <= 3 && raw_rect->right <= mon_bounds->right + 3) {
            *out_rect = *raw_rect;
            *out_is_show = true;
            *out_pos = TASKBAR_POS_LEFT;
            if (out_inward) *out_inward = tbWidth;
            return true;
        }
        if (abs(raw_rect->right - mon_bounds->right) <= 3 && raw_rect->left >= mon_bounds->left - 3) {
            *out_rect = *raw_rect;
            *out_is_show = true;
            *out_pos = TASKBAR_POS_RIGHT;
            if (out_inward) *out_inward = tbWidth;
            return true;
        }
        if (raw_rect->left < mon_bounds->left - 3 &&
            raw_rect->right <= mon_bounds->left + tbWidth &&
            raw_rect->right >= mon_bounds->left - 8) {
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
        if (raw_rect->right > mon_bounds->right + 3 &&
            raw_rect->left >= mon_bounds->right - tbWidth &&
            raw_rect->left <= mon_bounds->right + 8) {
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
            } else if (inward <= 10) {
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

    if (abs((rect.right - rect.left) - monWidth) <= 8) {
        int bottomDelta = rect.bottom - mi.rcMonitor.bottom;
        if (abs(bottomDelta) <= 3) {
            out_tb->rect = rect;
            out_tb->is_show = true;
            out_tb->position = TASKBAR_POS_BOTTOM;
            return true;
        }
        if (bottomDelta > 3) {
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
        out_tb->is_show = (abs(topDelta) <= 3);
        out_tb->position = TASKBAR_POS_TOP;
        return true;
    }

    int leftDelta = rect.left - mi.rcMonitor.left;
    if (abs(leftDelta) <= 3) {
        out_tb->rect = rect;
        out_tb->is_show = true;
        out_tb->position = TASKBAR_POS_LEFT;
        return true;
    }
    if (leftDelta < -3) {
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
    out_tb->is_show = (abs(rightDelta) <= 3);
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
    memset(&g_cachedMons, 0, sizeof(g_cachedMons));
    EnumDisplayMonitors(NULL, NULL, collect_mon_bounds_proc, (LPARAM)&g_cachedMons);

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

            int old_idx = -1;
            for (int k = 0; k < g_taskbarCount; k++) {
                if (g_taskbars[k].info.handle == dt.handles[i]) {
                    old_idx = k;
                    break;
                }
            }
            HMONITOR prev_mon = (old_idx >= 0) ? g_taskbars[old_idx].info.monitor : NULL;
            TaskbarInfo info;
            if (init_single_taskbar_info(dt.handles[i], dt.is_primary[i], &g_cachedMons, prev_mon, &info)) {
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
    g_needDiscovery = false;
}

/* Fast per-tick rect refresh without EnumWindows / EnumDisplayMonitors */
static bool refresh_taskbar_rects_fast(void) {
    if (g_taskbarCount <= 0 || g_cachedMons.count <= 0) return false;
    for (int i = 0; i < g_taskbarCount; i++) {
        HWND h = g_taskbars[i].info.handle;
        if (!IsWindow(h) || !IsWindowVisible(h)) {
            return false;
        }
        TaskbarInfo updated;
        if (!init_single_taskbar_info(h, g_taskbars[i].info.is_primary, &g_cachedMons,
                                      g_taskbars[i].info.monitor, &updated)) {
            return false;
        }
        g_taskbars[i].info = updated;
    }
    return true;
}

static double read_edid_diagonal_inches(const wchar_t *display_device_name) {
    if (!display_device_name || !*display_device_name) return 0.0;

    DISPLAY_DEVICEW dd;
    memset(&dd, 0, sizeof(dd));
    dd.cb = sizeof(dd);

    for (DWORD idx = 0; EnumDisplayDevicesW(display_device_name, idx, &dd, EDD_GET_DEVICE_INTERFACE_NAME); idx++) {
        if (!(dd.StateFlags & DISPLAY_DEVICE_ACTIVE)) continue;

        /* Format: \\?\DISPLAY#<MODEL>#<INSTANCE>#{guid} */
        const wchar_t *p = wcsstr(dd.DeviceID, L"DISPLAY#");
        if (!p) continue;
        p += 8;
        const wchar_t *sep1 = wcschr(p, L'#');
        if (!sep1 || sep1 == p) continue;
        const wchar_t *inst = sep1 + 1;
        const wchar_t *sep2 = wcschr(inst, L'#');
        if (!sep2 || sep2 == inst) continue;

        wchar_t regPath[512];
        int modelLen = (int)(sep1 - p);
        int instLen = (int)(sep2 - inst);
        _snwprintf(regPath, 512,
                   L"SYSTEM\\CurrentControlSet\\Enum\\DISPLAY\\%.*ls\\%.*ls\\Device Parameters",
                   modelLen, p, instLen, inst);
        regPath[511] = L'\0';

        HKEY hKey = NULL;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, regPath, 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
            continue;
        }

        BYTE edid[256];
        DWORD edidSize = sizeof(edid);
        DWORD regType = 0;
        LONG rc = RegQueryValueExW(hKey, L"EDID", NULL, &regType, edid, &edidSize);
        RegCloseKey(hKey);

        if (rc != ERROR_SUCCESS || regType != REG_BINARY || edidSize < 128) continue;

        double wMm = 0.0, hMm = 0.0;
        /* Prefer Detailed Timing Descriptor #1 (exact millimeters) */
        if (edid[54] != 0 || edid[55] != 0) {
            int dw = (int)edid[66] | (((int)edid[68] & 0xF0) << 4);
            int dh = (int)edid[67] | (((int)edid[68] & 0x0F) << 8);
            if (dw >= 100 && dh >= 60 && dw <= 3000 && dh <= 2000) {
                wMm = (double)dw;
                hMm = (double)dh;
            }
        }
        /* Fallback to EDID header cm values */
        if (wMm <= 0.0 && edid[21] > 0 && edid[22] > 0) {
            wMm = (double)edid[21] * 10.0;
            hMm = (double)edid[22] * 10.0;
        }

        if (wMm > 0.0 && hMm > 0.0) {
            return sqrt(wMm * wMm + hMm * hMm) / 25.4;
        }
    }
    return 0.0;
}

static double get_monitor_diagonal_inches(HMONITOR hMon) {
    MONITORINFOEXW mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    if (!hMon || !GetMonitorInfoW(hMon, (LPMONITORINFO)&mi)) return 0.0;

    double diag = read_edid_diagonal_inches(mi.szDevice);
    if (diag > 0.0) return diag;

    /* Fallback for virtual/RDP displays with no EDID */
    HDC hdc = CreateDCW(L"DISPLAY", mi.szDevice, NULL, NULL);
    if (!hdc) return 0.0;
    int wMm = GetDeviceCaps(hdc, HORZSIZE);
    int hMm = GetDeviceCaps(hdc, VERTSIZE);
    DeleteDC(hdc);
    return sqrt((double)wMm * (double)wMm + (double)hMm * (double)hMm) / 25.4;
}

static double get_primary_display_diagonal_inches(void) {
    if (g_cachedPrimaryDiagonal > 0.0) return g_cachedPrimaryDiagonal;
    POINT zero = { 0, 0 };
    HMONITOR hPri = MonitorFromPoint(zero, MONITOR_DEFAULTTOPRIMARY);
    g_cachedPrimaryDiagonal = get_monitor_diagonal_inches(hPri);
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
    if (g_cachedMaxDiagonal > 0.0) return g_cachedMaxDiagonal;
    double maxDiag = 0.0;
    EnumDisplayMonitors(NULL, NULL, enum_monitors_diag, (LPARAM)&maxDiag);
    g_cachedMaxDiagonal = maxDiag;
    return g_cachedMaxDiagonal;
}

static bool is_taskbar_popup_class(const wchar_t *cls) {
    if (!cls || !*cls) return false;
    return wcscmp(cls, L"#32768") == 0 ||
           wcscmp(cls, L"Xaml_WindowedPopupClass") == 0 ||
           wcscmp(cls, L"TopLevelWindowForOverflowXamlIsland") == 0 ||
           wcscmp(cls, L"TaskListThumbnailWnd") == 0 ||
           wcscmp(cls, L"Shell_InputSwitchTopLevelWindow") == 0 ||
           wcscmp(cls, L"Windows.UI.Core.CoreWindow") == 0 ||
           wcscmp(cls, L"NotifyIconOverflowWindow") == 0 ||
           wcscmp(cls, L"PopupHost") == 0 ||
           wcscmp(cls, L"Shell_LightDismissOverlay") == 0 ||
           wcscmp(cls, FLYOUT_WND_CLASS) == 0 ||
           wcscmp(cls, SUBMENU_WND_CLASS) == 0;
}

static bool is_ignored_shell_class(const wchar_t *cls) {
    if (!cls || !*cls) return false;
    if (is_taskbar_popup_class(cls)) return true;
    return wcscmp(cls, L"Progman") == 0 ||
           wcscmp(cls, L"WorkerW") == 0 ||
           wcscmp(cls, L"Shell_TrayWnd") == 0 ||
           wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0 ||
           wcscmp(cls, L"XamlExplorerHostIslandWindow") == 0 ||
           wcscmp(cls, L"Windows.UI.Composition.DesktopWindowContentBridge") == 0 ||
           wcscmp(cls, L"StartMenuExperienceHost") == 0 ||
           wcscmp(cls, L"MultitaskingViewFrame") == 0 ||
           wcscmp(cls, L"TaskSwitcherWnd") == 0 ||
           wcscmp(cls, L"#32771") == 0 ||
           wcscmp(cls, L"ForegroundStaging") == 0 ||
           wcscmp(cls, L"DV2ControlHost") == 0;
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

/* Returns the monitor if the foreground app is borderless fullscreen on it, else NULL */
static HMONITOR get_foreground_fullscreen_monitor(HWND fg) {
    if (!fg) return NULL;

    wchar_t cls[128];
    if (GetClassNameW(fg, cls, 128) > 0 && is_ignored_shell_class(cls)) {
        return NULL;
    }

    HMONITOR mon = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
    if (!mon) return NULL;

    WINDOWPLACEMENT wp;
    memset(&wp, 0, sizeof(WINDOWPLACEMENT));
    wp.length = sizeof(WINDOWPLACEMENT);
    if (GetWindowPlacement(fg, &wp) && wp.showCmd == SW_SHOWMAXIMIZED) {
        return NULL;
    }

    LONG_PTR style = GetWindowLongPtrW(fg, GWL_STYLE);
    if ((style & WS_CAPTION) == WS_CAPTION) return NULL;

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

    /* 3. Any visible classic Win32 popup menu (#32768) while taskbar is visible */
    HWND hMenu = FindWindowW(L"#32768", NULL);
    if (hMenu && !is_window_invisible(hMenu)) {
        return true;
    }

    /* 4. Visible Windows 11 XAML popup menu / Jump List owned by Explorer */
    if (shellPid != 0) {
        HWND hPopup = NULL;
        while ((hPopup = FindWindowExW(NULL, hPopup, L"Xaml_WindowedPopupClass", NULL)) != NULL) {
            DWORD pid = 0;
            GetWindowThreadProcessId(hPopup, &pid);
            if (pid == shellPid && !is_window_invisible(hPopup)) {
                RECT pr;
                if (GetWindowRect(hPopup, &pr) && pr.right > pr.left && pr.bottom > pr.top) {
                    return true;
                }
            }
        }
    }

    /* 5. Visible Win11/Win10 tray overflow flyout */
    HWND hOverflow = FindWindowW(L"TopLevelWindowForOverflowXamlIsland", NULL);
    if (hOverflow && !is_window_invisible(hOverflow)) return true;
    HWND hOldOverflow = FindWindowW(L"NotifyIconOverflowWindow", NULL);
    if (hOldOverflow && !is_window_invisible(hOldOverflow)) return true;

    /* 6. Foreground window is Start / Search / Quick Settings / Input Switcher */
    if (fg) {
        wchar_t cls[128];
        if (GetClassNameW(fg, cls, 128) > 0) {
            if (wcscmp(cls, L"Windows.UI.Core.CoreWindow") == 0 ||
                wcscmp(cls, L"Shell_InputSwitchTopLevelWindow") == 0 ||
                wcscmp(cls, L"TopLevelWindowForOverflowXamlIsland") == 0 ||
                wcscmp(cls, L"NotifyIconOverflowWindow") == 0) {
                return true;
            }
        }
    }

    /* 7. Cursor is over a taskbar popup / thumbnail / flyout */
    if (hasCursor) {
        HWND over = WindowFromPoint(cursorPt);
        HWND root = over ? GetAncestor(over, GA_ROOT) : NULL;
        if (root) {
            wchar_t cls[128];
            if (GetClassNameW(root, cls, 128) > 0 && is_taskbar_popup_class(cls)) {
                if (wcscmp(cls, L"Xaml_WindowedPopupClass") != 0) {
                    return true;
                }
                DWORD pid = 0;
                GetWindowThreadProcessId(root, &pid);
                if (pid == shellPid) {
                    return true;
                }
            }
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

/* Fast O(1) obscurer check before resorting to EnumWindows */
static bool evaluate_fast_obscured(TaskbarState *st, HWND fg) {
    const TaskbarInfo *tb = &st->info;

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

    return has_live_stack_obscurer(st);
}

static bool evaluate_enum_obscured(TaskbarState *st, const VisibleWinList *wins) {
    const TaskbarInfo *tb = &st->info;
    HWND fg = wins->fg;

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
        g_fastTickRequested = false;
        return;
    }

    g_fastTickRequested = false;
    ULONGLONG now = GetTickCount64();

    /* 1. Large-screen override check (uses cached diagonals) */
    if (!settings->disable_large_screen_override) {
        double currentDiag = (settings->detection_mode == SCREEN_DETECTION_ANY) ?
            get_max_display_diagonal_inches() : get_primary_display_diagonal_inches();
        if (currentDiag > settings->large_screen_threshold) {
            HWND h = get_main_taskbar_handle();
            if (h) cancel_autohide(h);
            g_taskbarCount = 0;
            g_lastAutoHideChecked = false;
            return;
        }
    }

    /* 2. Discover taskbars only when needed, otherwise do a fast rect refresh */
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
        if (h) cancel_autohide(h);
        g_wasFullscreenPaused = true;
        g_lastAutoHideChecked = false;
        g_timerCount++;
        return;
    } else if (g_wasFullscreenPaused || !g_lastAutoHideChecked || periodic_safety) {
        HWND h = get_main_taskbar_handle();
        if (h) set_autohide(h);
        g_wasFullscreenPaused = false;
        g_lastAutoHideChecked = true;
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
            g_fastTickRequested = true;
            g_timerCount++;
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
            } else if (evaluate_fast_obscured(&g_taskbars[i], fg)) {
                /* O(1) fast path: fg or live stack window already covers this taskbar */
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
            VisibleWinList wins;
            memset(&wins, 0, sizeof(wins));
            wins.fg = fg;
            EnumWindows(enum_visible_windows_proc, (LPARAM)&wins);

            for (int i = 0; i < g_taskbarCount; i++) {
                if (!decided[i]) {
                    bool obscured = evaluate_enum_obscured(&g_taskbars[i], &wins);
                    want_show[i] = !obscured;
                }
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
        if (act.send_hide && g_lastHoverOrMenuTick != 0 && (now - g_lastHoverOrMenuTick) < HIDE_GRACE_MS) {
            act.send_hide = false;
            g_fastTickRequested = true;
        }

        /* 5. Throttle duplicate 0x05D1 messages during Explorer slide animations */
        HWND hMain = get_main_taskbar_handle();
        if (hMain) {
            if (act.send_show) {
                bool dup = (g_lastMsgKind == 1 && g_lastMsgMonitor == act.show_monitor &&
                            (now - g_lastMsgTick) < MSG_THROTTLE_MS);
                if (!dup) {
                    PostMessageW(hMain, TRAY_BAR_FLAG, (WPARAM)1, (LPARAM)act.show_monitor);
                    g_lastMsgKind = 1;
                    g_lastMsgMonitor = act.show_monitor;
                    g_lastMsgTick = now;
                }
                g_fastTickRequested = true;
            } else if (act.send_hide) {
                bool dup = (g_lastMsgKind == 2 && (now - g_lastMsgTick) < MSG_THROTTLE_MS);
                if (!dup) {
                    PostMessageW(hMain, TRAY_BAR_FLAG, 0, 0);
                    g_lastMsgKind = 2;
                    g_lastMsgMonitor = NULL;
                    g_lastMsgTick = now;
                }
                g_fastTickRequested = true;
            } else {
                g_lastMsgKind = 0;
            }
        }
    }

    g_timerCount++;

    /* Clear handle caches periodically */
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
    g_lastMsgKind = 0;
    g_lastAutoHideChecked = false;
}

void taskbar_engine_stop(const AppSettings *settings) {
    taskbar_engine_restore(settings ? settings->show_taskbar_when_exit : true);
    if (g_hDwmapi && g_ownsDwmapiRef) {
        FreeLibrary(g_hDwmapi);
    }
    g_hDwmapi = NULL;
    g_ownsDwmapiRef = false;
    g_pfnDwmGetWindowAttribute = NULL;
}
