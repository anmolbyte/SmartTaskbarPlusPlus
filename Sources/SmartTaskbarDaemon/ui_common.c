#define _CRT_SECURE_NO_WARNINGS
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include "ui_common.h"
#include <commctrl.h>
#include <dwmapi.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static bool read_personalize_dword(const wchar_t *value_name, bool def_val) {
    HKEY hKey;
    DWORD value = 0;
    DWORD size = sizeof(value);
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                      0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        if (RegQueryValueExW(hKey, value_name, NULL, NULL, (LPBYTE)&value, &size) == ERROR_SUCCESS) {
            RegCloseKey(hKey);
            return (value != 0);
        }
        RegCloseKey(hKey);
    }
    return def_val;
}

bool ui_is_system_light_theme(void) {
    return read_personalize_dword(L"SystemUsesLightTheme", false);
}

bool ui_is_apps_light_theme(void) {
    return read_personalize_dword(L"AppsUseLightTheme", true);
}

typedef HRESULT (WINAPI *GetDpiForMonitorFn)(HMONITOR, int, UINT*, UINT*);
typedef UINT (WINAPI *GetDpiForWindowFn)(HWND);

static INIT_ONCE g_dpiInitOnce = INIT_ONCE_STATIC_INIT;
static GetDpiForMonitorFn g_pfnGetDpiForMonitor = NULL;
static GetDpiForWindowFn g_pfnGetDpiForWindow = NULL;

static BOOL CALLBACK init_dpi_procs(PINIT_ONCE InitOnce, PVOID Parameter, PVOID *lpContext) {
    (void)InitOnce; (void)Parameter; (void)lpContext;
    HMODULE hShcore = LoadLibraryW(L"shcore.dll");
    if (hShcore) {
        g_pfnGetDpiForMonitor = (GetDpiForMonitorFn)(void *)GetProcAddress(hShcore, "GetDpiForMonitor");
    }
    HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
    if (hUser32) {
        g_pfnGetDpiForWindow = (GetDpiForWindowFn)(void *)GetProcAddress(hUser32, "GetDpiForWindow");
    }
    return TRUE;
}

UINT ui_get_monitor_dpi(HMONITOR hMon) {
    InitOnceExecuteOnce(&g_dpiInitOnce, init_dpi_procs, NULL, NULL);
    if (hMon && g_pfnGetDpiForMonitor) {
        UINT dpiX = 96, dpiY = 96;
        if (SUCCEEDED(g_pfnGetDpiForMonitor(hMon, 0 /* MDT_EFFECTIVE_DPI */, &dpiX, &dpiY)) && dpiX > 0) {
            return dpiX;
        }
    }
    HDC hdc = GetDC(NULL);
    UINT dpi = hdc ? (UINT)GetDeviceCaps(hdc, LOGPIXELSX) : 96;
    if (hdc) ReleaseDC(NULL, hdc);
    return dpi ? dpi : 96;
}

UINT ui_get_window_dpi(HWND hwnd) {
    InitOnceExecuteOnce(&g_dpiInitOnce, init_dpi_procs, NULL, NULL);
    if (hwnd && g_pfnGetDpiForWindow) {
        UINT dpi = g_pfnGetDpiForWindow(hwnd);
        if (dpi > 0) return dpi;
    }
    if (hwnd) {
        return ui_get_monitor_dpi(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST));
    }
    return ui_get_monitor_dpi(NULL);
}

int ui_dip(int px, UINT dpi) {
    return MulDiv(px, (int)dpi, 96);
}

void ui_apply_dwm_popup_style(HWND hwnd, bool is_dark) {
    if (!hwnd) return;
    DWORD dval = 2; /* DWMWCP_ROUND */
    DwmSetWindowAttribute(hwnd, 33, &dval, sizeof(dval));
    BOOL dm = is_dark ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, 20, &dm, sizeof(dm));
}

void ui_apply_dwm_window_theme(HWND hwnd, bool is_dark) {
    if (!hwnd) return;
    BOOL dm = is_dark ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, 20, &dm, sizeof(dm));
}

void ui_format_brightness_text(int val, bool use_points, wchar_t *buf, size_t max_chars) {
    if (!buf || max_chars == 0) return;
    if (use_points) {
        swprintf(buf, max_chars, L"%d pts", val);
    } else {
        swprintf(buf, max_chars, L"%d%%", val);
    }
}

typedef struct {
    bool dragging;
    int grab_offset;
    int last_sent_val;
} JumpSliderState;

static int compute_slider_val_from_x(HWND hwnd, int client_x) {
    RECT rcChan = {0}, rcThumb = {0};
    SendMessageW(hwnd, TBM_GETCHANNELRECT, 0, (LPARAM)&rcChan);
    SendMessageW(hwnd, TBM_GETTHUMBRECT, 0, (LPARAM)&rcThumb);

    int minVal = (int)SendMessageW(hwnd, TBM_GETRANGEMIN, 0, 0);
    int maxVal = (int)SendMessageW(hwnd, TBM_GETRANGEMAX, 0, 0);
    if (maxVal <= minVal) return minVal;

    int thumbW = rcThumb.right - rcThumb.left;
    if (thumbW < 0) thumbW = 0;

    int leftBound = rcChan.left + thumbW / 2;
    int rightBound = rcChan.right - thumbW / 2;
    if (rightBound <= leftBound) {
        leftBound = rcChan.left;
        rightBound = rcChan.right;
    }
    if (rightBound <= leftBound) return minVal;

    if (client_x <= leftBound) return minVal;
    if (client_x >= rightBound) return maxVal;

    double ratio = (double)(client_x - leftBound) / (double)(rightBound - leftBound);
    int val = minVal + (int)lround(ratio * (double)(maxVal - minVal));
    if (val < minVal) val = minVal;
    if (val > maxVal) val = maxVal;
    return val;
}

static bool forward_wheel_to_page(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam, LRESULT *out_res) {
    HWND hParent = GetParent(hwnd);
    if (hParent && (GetWindowLongPtrW(hParent, GWL_STYLE) & WS_CHILD) != 0) {
        LRESULT res = SendMessageW(hParent, uMsg, wParam, lParam);
        if (out_res) *out_res = res;
        return true;
    }
    return false;
}

static LRESULT CALLBACK JumpSliderSubclassProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam,
                                                 UINT_PTR uIdSubclass, DWORD_PTR dwRefData) {
    (void)uIdSubclass;
    JumpSliderState *st = (JumpSliderState *)dwRefData;

    switch (uMsg) {
        case WM_LBUTTONDOWN: {
            if (!st || !IsWindowEnabled(hwnd)) break;
            POINT pt = { (short)LOWORD(lParam), (short)HIWORD(lParam) };
            RECT rcThumb = {0};
            SendMessageW(hwnd, TBM_GETTHUMBRECT, 0, (LPARAM)&rcThumb);

            bool clickedThumb = (PtInRect(&rcThumb, pt) != FALSE);
            if (clickedThumb) {
                int thumbCenter = (rcThumb.left + rcThumb.right) / 2;
                st->grab_offset = pt.x - thumbCenter;
            } else {
                st->grab_offset = 0;
            }

            if (GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_TABSTOP) {
                SetFocus(hwnd);
            }
            SetCapture(hwnd);
            st->dragging = true;

            int val = compute_slider_val_from_x(hwnd, pt.x - st->grab_offset);
            int curPos = (int)SendMessageW(hwnd, TBM_GETPOS, 0, 0);
            st->last_sent_val = val;
            if (val != curPos || !clickedThumb) {
                SendMessageW(hwnd, TBM_SETPOS, TRUE, val);
                HWND hParent = GetParent(hwnd);
                if (hParent) {
                    SendMessageW(hParent, WM_HSCROLL, MAKEWPARAM(TB_THUMBPOSITION, val), (LPARAM)hwnd);
                }
            }
            return 0;
        }

        case WM_MOUSEMOVE: {
            if (st && st->dragging && GetCapture() == hwnd) {
                POINT pt = { (short)LOWORD(lParam), (short)HIWORD(lParam) };
                int val = compute_slider_val_from_x(hwnd, pt.x - st->grab_offset);
                if (val != st->last_sent_val) {
                    st->last_sent_val = val;
                    SendMessageW(hwnd, TBM_SETPOS, TRUE, val);
                    HWND hParent = GetParent(hwnd);
                    if (hParent) {
                        SendMessageW(hParent, WM_HSCROLL, MAKEWPARAM(TB_THUMBTRACK, val), (LPARAM)hwnd);
                    }
                }
                return 0;
            }
            break;
        }

        case WM_LBUTTONUP: {
            if (st && st->dragging) {
                POINT pt = { (short)LOWORD(lParam), (short)HIWORD(lParam) };
                int val = compute_slider_val_from_x(hwnd, pt.x - st->grab_offset);
                st->dragging = false;
                if (GetCapture() == hwnd) ReleaseCapture();

                SendMessageW(hwnd, TBM_SETPOS, TRUE, val);
                HWND hParent = GetParent(hwnd);
                if (hParent) {
                    if (val != st->last_sent_val) {
                        st->last_sent_val = val;
                        SendMessageW(hParent, WM_HSCROLL, MAKEWPARAM(TB_THUMBPOSITION, val), (LPARAM)hwnd);
                    }
                    SendMessageW(hParent, WM_HSCROLL, MAKEWPARAM(TB_ENDTRACK, val), (LPARAM)hwnd);
                }
                return 0;
            }
            break;
        }

        case WM_CAPTURECHANGED: {
            if (st && st->dragging && (HWND)lParam != hwnd) {
                st->dragging = false;
                int val = (int)SendMessageW(hwnd, TBM_GETPOS, 0, 0);
                HWND hParent = GetParent(hwnd);
                if (hParent) {
                    SendMessageW(hParent, WM_HSCROLL, MAKEWPARAM(TB_ENDTRACK, val), (LPARAM)hwnd);
                }
            }
            break;
        }

        case WM_KEYDOWN: {
            if (wParam == VK_ESCAPE) {
                HWND hParent = GetParent(hwnd);
                if (hParent && (GetWindowLongPtrW(hParent, GWL_STYLE) & WS_POPUP) != 0) {
                    SendMessageW(hParent, uMsg, wParam, lParam);
                    return 0;
                }
            }
            break;
        }

        case WM_MOUSEWHEEL: {
            LRESULT res = 0;
            if (forward_wheel_to_page(hwnd, uMsg, wParam, lParam, &res)) {
                return res;
            }
            break;
        }

        case WM_NCDESTROY:
            RemoveWindowSubclass(hwnd, JumpSliderSubclassProc, uIdSubclass);
            free(st);
            break;
    }

    return DefSubclassProc(hwnd, uMsg, wParam, lParam);
}

static LRESULT CALLBACK WheelForwardSubclassProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam,
                                                 UINT_PTR uIdSubclass, DWORD_PTR dwRefData) {
    if (uMsg == WM_MOUSEWHEEL) {
        if (dwRefData != 0 && SendMessageW(hwnd, CB_GETDROPPEDSTATE, 0, 0) != 0) {
            return DefSubclassProc(hwnd, uMsg, wParam, lParam);
        }
        LRESULT res = 0;
        if (forward_wheel_to_page(hwnd, uMsg, wParam, lParam, &res)) {
            return res;
        }
        return 0;
    }
    if (uMsg == WM_NCDESTROY) {
        RemoveWindowSubclass(hwnd, WheelForwardSubclassProc, uIdSubclass);
    }
    return DefSubclassProc(hwnd, uMsg, wParam, lParam);
}

void ui_attach_jump_slider(HWND hTrack) {
    if (!hTrack) return;
    DWORD_PTR existing = 0;
    if (GetWindowSubclass(hTrack, JumpSliderSubclassProc, 1, &existing)) {
        return;
    }
    JumpSliderState *st = (JumpSliderState *)calloc(1, sizeof(JumpSliderState));
    if (!st) return;
    st->last_sent_val = -1;
    if (!SetWindowSubclass(hTrack, JumpSliderSubclassProc, 1, (DWORD_PTR)st)) {
        free(st);
    }
}

void ui_disable_wheel_scroll(HWND hwnd, bool allow_when_dropped) {
    if (!hwnd) return;
    SetWindowSubclass(hwnd, WheelForwardSubclassProc, 2, (DWORD_PTR)(allow_when_dropped ? 1 : 0));
}
