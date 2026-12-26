#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include "flyout.h"
#include "brightness.h"
#include "magnification_effect.h"
#include "taskbar_engine.h"
#include "ui_common.h"
#include "resource.h"

void daemon_log(const char *fmt, ...);
void settings_ui_refresh(void);

#define FLYOUT_CLASS_NAME    L"SmartTaskbar_Brightness_Flyout_Class"
#define SUBMENU_CLASS_NAME   L"SmartTaskbar_Submenu_Flyout_Class"
#define WM_APP_FLYOUT_DISMISS (WM_APP + 50)
#define MAX_MENU_ROWS        48
#define IDC_FLYOUT_GEAR_BASE 500

typedef enum {
    SUBMENU_NONE = 0,
    SUBMENU_EFFECTS = 1,
    SUBMENU_MONITOR = 2
} SubmenuMode;

typedef struct {
    BYTE code;
    const wchar_t *label;
} InputSourceDef;

static const InputSourceDef g_inputDefs[] = {
    { 0x0F, L"Input: DisplayPort 1" },
    { 0x10, L"Input: DisplayPort 2" },
    { 0x11, L"Input: HDMI 1" },
    { 0x12, L"Input: HDMI 2" },
    { 0x13, L"Input: HDMI 3" },
    { 0x1B, L"Input: USB-C" },
    { 0x03, L"Input: DVI 1" },
    { 0x01, L"Input: VGA 1" },
};

typedef struct {
    UINT id;
    wchar_t text[72];
    bool is_separator;
    bool is_checked;
    bool is_bold;
    bool has_submenu;
    RECT rect;
} MenuRow;

typedef struct {
    HWND hLabelName;
    HWND hBtnGear;
    HWND hLabelVal;
    HWND hTrackbar;
    int monitor_index;
} MonitorControls;

typedef struct {
    UINT id;
    const wchar_t *title;
    const char *effect_name;
} EffectDef;

static const EffectDef g_effectDefs[] = {
    { IDM_EFFECT_NEGATIVE,      L"Negative",           "Negative" },
    { IDM_EFFECT_SMART_1,       L"Smart Invert 1",     "NegativeHueShift180Variation1" },
    { IDM_EFFECT_SMART_2,       L"Smart Invert 2",     "NegativeHueShift180Variation2" },
    { IDM_EFFECT_SMART_3,       L"Smart Invert 3",     "NegativeHueShift180Variation3" },
    { IDM_EFFECT_SMART_4,       L"Smart Invert 4",     "NegativeHueShift180Variation4" },
    { IDM_EFFECT_GRAYSCALE,     L"Grayscale",          "GrayScale" },
    { IDM_EFFECT_SEPIA,         L"Sepia",              "Sepia" },
    { IDM_EFFECT_RED,           L"Night Red",          "Red" },
    { IDM_EFFECT_HUESHIFT,      L"Hue Shift",          "HueShift180" },
    { IDM_EFFECT_NEG_GRAYSCALE, L"Negative Grayscale", "NegativeGrayScale" },
    { IDM_EFFECT_NEG_SEPIA,     L"Negative Sepia",     "NegativeSepia" },
    { IDM_EFFECT_NEG_RED,       L"Negative Red",       "NegativeRed" },
    { IDM_EFFECT_NEG_HUESHIFT,  L"Negative Hue Shift", "NegativeHueShift180" },
};

static HWND g_hFlyout = NULL;
static HWND g_hSubmenu = NULL;
static HINSTANCE g_hInstance = NULL;
static HWND g_hDaemonWnd = NULL;
static AppSettings *g_settings = NULL;
static ULONGLONG g_lastDeactivateTick = 0;
static HHOOK g_hMouseHook = NULL;
static int g_mainPressedRow = -1;
static int g_subPressedRow = -1;

static LRESULT CALLBACK FlyoutMouseHookProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION && g_hFlyout && IsWindowVisible(g_hFlyout)) {
        if (wParam == WM_LBUTTONDOWN || wParam == WM_RBUTTONDOWN || wParam == WM_MBUTTONDOWN ||
            wParam == WM_NCLBUTTONDOWN || wParam == WM_NCRBUTTONDOWN || wParam == WM_NCMBUTTONDOWN) {
            MSLLHOOKSTRUCT *ms = (MSLLHOOKSTRUCT *)lParam;
            POINT pt = ms->pt;
            RECT rcMain;
            bool inside = (GetWindowRect(g_hFlyout, &rcMain) && PtInRect(&rcMain, pt));
            if (!inside && g_hSubmenu && IsWindowVisible(g_hSubmenu)) {
                RECT rcSub;
                if (GetWindowRect(g_hSubmenu, &rcSub) && PtInRect(&rcSub, pt)) {
                    inside = true;
                }
            }
            if (!inside) {
                g_lastDeactivateTick = GetTickCount64();
                PostMessageW(g_hFlyout, WM_APP_FLYOUT_DISMISS, 0, 0);
            }
        }
    }
    return CallNextHookEx(g_hMouseHook, nCode, wParam, lParam);
}

static void flyout_install_mouse_hook(void) {
    if (!g_hMouseHook) {
        g_hMouseHook = SetWindowsHookExW(WH_MOUSE_LL, FlyoutMouseHookProc, g_hInstance, 0);
    }
}

static void flyout_remove_mouse_hook(void) {
    if (g_hMouseHook) {
        UnhookWindowsHookEx(g_hMouseHook);
        g_hMouseHook = NULL;
    }
}

static HFONT g_hFontNormal = NULL;
static HFONT g_hFontBold = NULL;
static HBRUSH g_hBgBrush = NULL;
static HBRUSH g_hHoverBrush = NULL;
static HPEN g_hSepPen = NULL;
static HPEN g_hGlyphPen = NULL;
static HPEN g_hHoverPen = NULL;
static HPEN g_hBorderPen = NULL;
static COLORREF g_textColor = RGB(242, 242, 242);
static COLORREF g_subTextColor = RGB(175, 175, 175);
static COLORREF g_bgColor = RGB(32, 32, 32);
static COLORREF g_hoverColor = RGB(52, 52, 52);
static COLORREF g_borderColor = RGB(62, 62, 62);
static COLORREF g_sepColor = RGB(56, 56, 56);
static bool g_isDarkTheme = true;
static bool g_themeInitialized = false;
static bool g_commonCtrlsInit = false;
static UINT g_currentDpi = 96;
static UINT g_fontDpi = 0;
static UINT g_penDpi = 0;

static MonitorControls g_controls[MAX_APP_MONITORS];
static int g_controlCount = 0;

static MenuRow g_mainRows[MAX_MENU_ROWS];
static int g_mainRowCount = 0;
static int g_mainHovered = -1;
static bool g_mainTrackingLeave = false;

static MenuRow g_subRows[MAX_MENU_ROWS];
static int g_subRowCount = 0;
static int g_subHovered = -1;
static bool g_subTrackingLeave = false;
static SubmenuMode g_submenuMode = SUBMENU_NONE;
static int g_submenuMonIdx = -1;
static char g_submenuMonHwId[128] = "";

static void ensure_common_controls(void) {
    if (g_commonCtrlsInit) return;
    INITCOMMONCONTROLSEX icc;
    memset(&icc, 0, sizeof(icc));
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_BAR_CLASSES | ICC_STANDARD_CLASSES | ICC_UPDOWN_CLASS;
    InitCommonControlsEx(&icc);
    g_commonCtrlsInit = true;
}

static void update_theme_colors(UINT dpi) {
    bool dark = !ui_is_system_light_theme();
    if (g_themeInitialized && dark == g_isDarkTheme && dpi == g_penDpi) {
        return;
    }
    g_isDarkTheme = dark;
    g_themeInitialized = true;
    g_penDpi = dpi;

    if (g_isDarkTheme) {
        g_bgColor = RGB(32, 32, 32);
        g_hoverColor = RGB(52, 52, 52);
        g_borderColor = RGB(62, 62, 62);
        g_sepColor = RGB(56, 56, 56);
        g_textColor = RGB(242, 242, 242);
        g_subTextColor = RGB(175, 175, 175);
    } else {
        g_bgColor = RGB(248, 248, 248);
        g_hoverColor = RGB(230, 230, 230);
        g_borderColor = RGB(205, 205, 205);
        g_sepColor = RGB(222, 222, 222);
        g_textColor = RGB(20, 20, 20);
        g_subTextColor = RGB(95, 95, 95);
    }

    if (g_hBgBrush) DeleteObject(g_hBgBrush);
    if (g_hHoverBrush) DeleteObject(g_hHoverBrush);
    if (g_hSepPen) DeleteObject(g_hSepPen);
    if (g_hGlyphPen) DeleteObject(g_hGlyphPen);
    if (g_hHoverPen) DeleteObject(g_hHoverPen);
    if (g_hBorderPen) DeleteObject(g_hBorderPen);

    int penW = ui_dip(15, dpi) / 10;
    if (penW < 1) penW = 1;

    g_hBgBrush = CreateSolidBrush(g_bgColor);
    g_hHoverBrush = CreateSolidBrush(g_hoverColor);
    g_hSepPen = CreatePen(PS_SOLID, 1, g_sepColor);
    g_hGlyphPen = CreatePen(PS_SOLID, penW, g_textColor);
    g_hHoverPen = CreatePen(PS_SOLID, 1, g_hoverColor);
    g_hBorderPen = CreatePen(PS_SOLID, 1, g_borderColor);
}

static void create_fonts(UINT dpi) {
    if (g_hFontNormal && g_hFontBold && dpi == g_fontDpi) return;
    if (g_hFontNormal) DeleteObject(g_hFontNormal);
    if (g_hFontBold) DeleteObject(g_hFontBold);

    int textHeight = -MulDiv(10, (int)dpi, 72);
    g_hFontNormal = CreateFontW(textHeight, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    g_hFontBold = CreateFontW(textHeight, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                              DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                              CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    g_fontDpi = dpi;
}

static void clear_controls(void) {
    for (int i = 0; i < g_controlCount; i++) {
        if (g_controls[i].hLabelName) DestroyWindow(g_controls[i].hLabelName);
        if (g_controls[i].hBtnGear)   DestroyWindow(g_controls[i].hBtnGear);
        if (g_controls[i].hLabelVal)  DestroyWindow(g_controls[i].hLabelVal);
        if (g_controls[i].hTrackbar)  DestroyWindow(g_controls[i].hTrackbar);
    }
    g_controlCount = 0;
}

static void add_menu_row_h(MenuRow *rows, int *count, UINT id, const wchar_t *text,
                           bool is_sep, bool is_checked, bool is_bold, bool has_submenu,
                           int width, int *curY, UINT dpi, int itemDipH) {
    if (*count >= MAX_MENU_ROWS) return;
    MenuRow *r = &rows[*count];
    memset(r, 0, sizeof(MenuRow));
    r->id = id;
    r->is_separator = is_sep;
    r->is_checked = is_checked;
    r->is_bold = is_bold;
    r->has_submenu = has_submenu;
    if (text) {
        wcsncpy(r->text, text, (sizeof(r->text) / sizeof(wchar_t)) - 1);
    }

    int rowH = is_sep ? ui_dip(9, dpi) : ui_dip(itemDipH, dpi);
    int insetX = ui_dip(5, dpi);
    r->rect.left = insetX;
    r->rect.top = *curY;
    r->rect.right = width - insetX;
    r->rect.bottom = *curY + rowH;

    *curY += rowH;
    (*count)++;
}

static void add_menu_row(MenuRow *rows, int *count, UINT id, const wchar_t *text,
                         bool is_sep, bool is_checked, bool is_bold, bool has_submenu,
                         int width, int *curY, UINT dpi) {
    add_menu_row_h(rows, count, id, text, is_sep, is_checked, is_bold, has_submenu, width, curY, dpi, 32);
}

static int hit_test_rows(const MenuRow *rows, int count, POINT pt) {
    for (int i = 0; i < count; i++) {
        if (!rows[i].is_separator && PtInRect(&rows[i].rect, pt)) {
            return i;
        }
    }
    return -1;
}

static void draw_popup_surface(HWND hwnd, HDC targetDC, const MenuRow *rows, int rowCount, int hoveredIdx, UINT dpi) {
    RECT rc;
    GetClientRect(hwnd, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return;

    HDC hdc = CreateCompatibleDC(targetDC);
    HBITMAP hbm = CreateCompatibleBitmap(targetDC, w, h);
    if (!hdc || !hbm) {
        if (hdc) DeleteDC(hdc);
        if (hbm) DeleteObject(hbm);
        hdc = targetDC;
    }
    HBITMAP oldBm = (hdc != targetDC) ? (HBITMAP)SelectObject(hdc, hbm) : NULL;

    FillRect(hdc, &rc, g_hBgBrush);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, g_textColor);

    int padText = ui_dip(28, dpi);
    int radius = ui_dip(5, dpi);

    for (int i = 0; i < rowCount; i++) {
        const MenuRow *r = &rows[i];
        if (r->is_separator) {
            if (r->rect.right <= r->rect.left || r->rect.bottom <= r->rect.top) {
                continue;
            }
            int midY = (r->rect.top + r->rect.bottom) / 2;
            HPEN oldP = (HPEN)SelectObject(hdc, g_hSepPen);
            MoveToEx(hdc, r->rect.left + ui_dip(5, dpi), midY, NULL);
            LineTo(hdc, r->rect.right - ui_dip(5, dpi), midY);
            SelectObject(hdc, oldP);
            continue;
        }

        if (i == hoveredIdx) {
            HBRUSH oldB = (HBRUSH)SelectObject(hdc, g_hHoverBrush);
            HPEN oldP = (HPEN)SelectObject(hdc, g_hHoverPen);
            RoundRect(hdc, r->rect.left, r->rect.top, r->rect.right, r->rect.bottom, radius, radius);
            SelectObject(hdc, oldP);
            SelectObject(hdc, oldB);
        }

        int midY = (r->rect.top + r->rect.bottom) / 2;
        int checkCenterX = r->rect.left + ui_dip(13, dpi);
        int chevCenterX = r->rect.right - ui_dip(11, dpi);

        if (r->is_checked) {
            HPEN oldP = (HPEN)SelectObject(hdc, g_hGlyphPen);
            MoveToEx(hdc, checkCenterX - ui_dip(4, dpi), midY, NULL);
            LineTo(hdc, checkCenterX - ui_dip(1, dpi), midY + ui_dip(3, dpi));
            LineTo(hdc, checkCenterX + ui_dip(5, dpi), midY - ui_dip(3, dpi));
            SelectObject(hdc, oldP);
        }

        HFONT hFont = (r->is_bold && g_hFontBold) ? g_hFontBold : g_hFontNormal;
        HFONT oldF = (HFONT)SelectObject(hdc, hFont);
        RECT tr = r->rect;
        tr.left += padText;
        tr.right -= r->has_submenu ? ui_dip(20, dpi) : ui_dip(8, dpi);
        DrawTextW(hdc, r->text, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        SelectObject(hdc, oldF);

        if (r->has_submenu) {
            HPEN oldP = (HPEN)SelectObject(hdc, g_hGlyphPen);
            MoveToEx(hdc, chevCenterX - ui_dip(2, dpi), midY - ui_dip(4, dpi), NULL);
            LineTo(hdc, chevCenterX + ui_dip(2, dpi), midY);
            LineTo(hdc, chevCenterX - ui_dip(2, dpi), midY + ui_dip(4, dpi));
            SelectObject(hdc, oldP);
        }
    }

    HPEN oldBorder = (HPEN)SelectObject(hdc, g_hBorderPen);
    HBRUSH oldBrush = (HBRUSH)SelectObject(hdc, GetStockObject(NULL_BRUSH));
    Rectangle(hdc, rc.left, rc.top, rc.right, rc.bottom);
    SelectObject(hdc, oldBrush);
    SelectObject(hdc, oldBorder);

    if (hdc != targetDC) {
        BitBlt(targetDC, 0, 0, w, h, hdc, 0, 0, SRCCOPY);
        SelectObject(hdc, oldBm);
        DeleteObject(hbm);
        DeleteDC(hdc);
    }
}

static bool is_popup_window_or_child(HWND target) {
    if (!target) return false;
    if (target == g_hFlyout || target == g_hSubmenu) return true;
    if (g_hFlyout && IsChild(g_hFlyout, target)) return true;
    if (g_hSubmenu && IsChild(g_hSubmenu, target)) return true;
    return false;
}

static void submenu_hide(void) {
    if (g_hSubmenu && IsWindowVisible(g_hSubmenu)) {
        ShowWindow(g_hSubmenu, SW_HIDE);
    }
    g_subHovered = -1;
    g_subTrackingLeave = false;
    g_submenuMode = SUBMENU_NONE;
    g_submenuMonIdx = -1;
    g_submenuMonHwId[0] = '\0';
}

static void build_submenu_rows(int width, UINT dpi) {
    g_subRowCount = 0;
    int curY = ui_dip(6, dpi);
    bool enabled = false;
    char activeEff[64] = "";
    CustomColorMatrix customs[MAX_CUSTOM_MATRICES];
    int customCount = 0;

    if (g_settings) {
        settings_lock();
        enabled = g_settings->is_negative_enabled;
        settings_copy_str(activeEff, sizeof(activeEff), g_settings->active_color_effect);
        customCount = g_settings->custom_matrix_count;
        if (customCount > MAX_CUSTOM_MATRICES) customCount = MAX_CUSTOM_MATRICES;
        if (customCount > 0) {
            memcpy(customs, g_settings->custom_matrices, sizeof(CustomColorMatrix) * (size_t)customCount);
        }
        settings_unlock();
    }

    int itemDipH = (customCount > 6) ? 26 : 32;
    add_menu_row_h(g_subRows, &g_subRowCount, IDM_EFFECT_TOGGLE, L"Enabled", false, enabled, true, false, width, &curY, dpi, itemDipH);
    add_menu_row_h(g_subRows, &g_subRowCount, 0, NULL, true, false, false, false, width, &curY, dpi, itemDipH);

    int numEffects = (int)(sizeof(g_effectDefs) / sizeof(g_effectDefs[0]));
    for (int i = 0; i < numEffects; i++) {
        bool checked = (_stricmp(activeEff, g_effectDefs[i].effect_name) == 0);
        add_menu_row_h(g_subRows, &g_subRowCount, g_effectDefs[i].id, g_effectDefs[i].title,
                       false, checked, false, false, width, &curY, dpi, itemDipH);
    }

    if (customCount > 0) {
        add_menu_row_h(g_subRows, &g_subRowCount, 0, NULL, true, false, false, false, width, &curY, dpi, itemDipH);
        for (int i = 0; i < customCount; i++) {
            wchar_t titleW[72];
            utf8_to_wide(customs[i].name, titleW, 72);
            bool checked = (_stricmp(activeEff, customs[i].name) == 0);
            add_menu_row_h(g_subRows, &g_subRowCount, (UINT)(IDM_EFFECT_CUSTOM_BASE + i), titleW,
                           false, checked, false, false, width, &curY, dpi, itemDipH);
        }
    }
}

static void position_and_show_submenu(int anchorTopScreenY, int subWidth, int subHeight, const MONITORINFO *mi, UINT dpi) {
    if (!g_hSubmenu) {
        g_hSubmenu = CreateWindowExW(
            WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
            SUBMENU_CLASS_NAME,
            L"SmartTaskbar++ Submenu",
            WS_POPUP | WS_CLIPCHILDREN,
            0, 0, subWidth, subHeight,
            g_hFlyout, NULL, g_hInstance, NULL
        );
        if (!g_hSubmenu) return;
    }
    ui_apply_dwm_popup_style(g_hSubmenu, g_isDarkTheme);

    RECT rcMain;
    GetWindowRect(g_hFlyout, &rcMain);

    int overlap = ui_dip(4, dpi);
    int x = rcMain.right - overlap;
    if (x + subWidth > mi->rcWork.right - ui_dip(6, dpi)) {
        x = rcMain.left - subWidth + overlap;
    }
    if (x < mi->rcWork.left + ui_dip(6, dpi)) {
        x = mi->rcWork.left + ui_dip(6, dpi);
    }

    int y = anchorTopScreenY - ui_dip(6, dpi);
    if (y + subHeight > mi->rcWork.bottom - ui_dip(6, dpi)) {
        y = mi->rcWork.bottom - subHeight - ui_dip(6, dpi);
    }
    if (y < mi->rcWork.top + ui_dip(6, dpi)) {
        y = mi->rcWork.top + ui_dip(6, dpi);
    }

    g_subHovered = -1;
    SetWindowPos(g_hSubmenu, HWND_TOPMOST, x, y, subWidth, subHeight, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(g_hSubmenu, NULL, FALSE);
}

static void show_screen_effects_submenu(int anchorRowIdx) {
    if (!g_hFlyout || anchorRowIdx < 0 || anchorRowIdx >= g_mainRowCount) return;

    UINT dpi = g_currentDpi;
    int colW = ui_dip(216, dpi);
    build_submenu_rows(colW, dpi);
    if (g_subRowCount <= 0) return;
    int padY = ui_dip(6, dpi);
    int subWidth = colW;
    int subHeight = g_subRows[g_subRowCount - 1].rect.bottom + padY;

    HMONITOR hMon = MonitorFromWindow(g_hFlyout, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(hMon, &mi)) {
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &mi.rcWork, 0);
    }

    int maxH = (mi.rcWork.bottom - mi.rcWork.top) - ui_dip(16, dpi);
    if (subHeight > maxH && g_subRowCount > 4) {
        int split = (g_subRowCount + 1) / 2;
        if (g_subRows[split].is_separator && split + 1 < g_subRowCount) split++;

        /* Drop any trailing separator at the bottom of column 1 */
        int col1End = split - 1;
        while (col1End >= 0 && g_subRows[col1End].is_separator) {
            memset(&g_subRows[col1End].rect, 0, sizeof(RECT));
            col1End--;
        }

        int insetX = ui_dip(5, dpi);
        int col2Y = padY;
        bool col2HasItem = false;
        for (int i = split; i < g_subRowCount; i++) {
            if (!col2HasItem && g_subRows[i].is_separator) {
                memset(&g_subRows[i].rect, 0, sizeof(RECT));
                continue;
            }
            col2HasItem = true;
            int rowH = g_subRows[i].rect.bottom - g_subRows[i].rect.top;
            g_subRows[i].rect.left = colW + insetX;
            g_subRows[i].rect.right = colW * 2 - insetX;
            g_subRows[i].rect.top = col2Y;
            g_subRows[i].rect.bottom = col2Y + rowH;
            col2Y += rowH;
        }
        int col1H = (col1End >= 0 ? g_subRows[col1End].rect.bottom : padY) + padY;
        int col2H = col2Y + padY;
        subWidth = colW * 2;
        subHeight = (col1H > col2H) ? col1H : col2H;
    }

    POINT rowTopLeft = { 0, g_mainRows[anchorRowIdx].rect.top };
    ClientToScreen(g_hFlyout, &rowTopLeft);
    g_submenuMode = SUBMENU_EFFECTS;
    g_submenuMonIdx = -1;
    g_submenuMonHwId[0] = '\0';
    position_and_show_submenu(rowTopLeft.y, subWidth, subHeight, &mi, dpi);
}

static void show_monitor_submenu(int ctrl_idx) {
    if (!g_hFlyout || ctrl_idx < 0 || ctrl_idx >= g_controlCount) return;
    int mon_idx = g_controls[ctrl_idx].monitor_index;
    MonitorInfo info;
    if (!brightness_get_info(mon_idx, &info)) return;

    if (g_submenuMode == SUBMENU_MONITOR && g_submenuMonIdx == mon_idx &&
        g_hSubmenu && IsWindowVisible(g_hSubmenu)) {
        submenu_hide();
        return;
    }

    UINT dpi = g_currentDpi;
    int colW = ui_dip(224, dpi);
    int padY = ui_dip(6, dpi);
    int curY = padY;
    g_subRowCount = 0;

    if (!info.is_internal && info.has_physical_handle) {
        int numInputs = (int)(sizeof(g_inputDefs) / sizeof(g_inputDefs[0]));
        for (int k = 0; k < numInputs; k++) {
            add_menu_row_h(g_subRows, &g_subRowCount, (UINT)(IDM_MON_INPUT_BASE + k),
                           g_inputDefs[k].label, false, false, false, false, colW, &curY, dpi, 28);
        }
        add_menu_row_h(g_subRows, &g_subRowCount, 0, NULL, true, false, false, false, colW, &curY, dpi, 28);
        add_menu_row_h(g_subRows, &g_subRowCount, IDM_MON_POWER_OFF, L"Turn Off Display (Standby)",
                       false, false, false, false, colW, &curY, dpi, 28);
        add_menu_row_h(g_subRows, &g_subRowCount, IDM_MON_POWER_ON, L"Power On Display",
                       false, false, false, false, colW, &curY, dpi, 28);
        add_menu_row_h(g_subRows, &g_subRowCount, 0, NULL, true, false, false, false, colW, &curY, dpi, 28);
    }
    add_menu_row_h(g_subRows, &g_subRowCount, IDM_MON_SETTINGS, L"Display Settings...",
                   false, false, true, false, colW, &curY, dpi, 30);

    if (g_subRowCount <= 0) return;
    int subHeight = g_subRows[g_subRowCount - 1].rect.bottom + padY;

    HMONITOR hMon = MonitorFromWindow(g_hFlyout, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(hMon, &mi)) {
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &mi.rcWork, 0);
    }

    RECT rcBtn = { 0 };
    if (g_controls[ctrl_idx].hBtnGear) {
        GetWindowRect(g_controls[ctrl_idx].hBtnGear, &rcBtn);
    } else {
        GetWindowRect(g_hFlyout, &rcBtn);
    }

    g_submenuMode = SUBMENU_MONITOR;
    g_submenuMonIdx = mon_idx;
    settings_copy_str(g_submenuMonHwId, sizeof(g_submenuMonHwId), info.hardware_id);
    position_and_show_submenu(rcBtn.top, colW, subHeight, &mi, dpi);
}

static void execute_menu_command(UINT cmd) {
    if (!cmd) return;

    if (cmd == IDM_SCREEN_EFFECTS_SUBMENU) {
        for (int i = 0; i < g_mainRowCount; i++) {
            if (g_mainRows[i].id == IDM_SCREEN_EFFECTS_SUBMENU) {
                if (!g_hSubmenu || !IsWindowVisible(g_hSubmenu) || g_submenuMode != SUBMENU_EFFECTS) {
                    show_screen_effects_submenu(i);
                }
                break;
            }
        }
        return;
    }

    char targetMonId[128] = "";
    settings_copy_str(targetMonId, sizeof(targetMonId), g_submenuMonHwId);

    flyout_hide();

    switch (cmd) {
        case IDM_LINK_BRIGHTNESS:
            if (g_settings) {
                settings_lock();
                g_settings->link_brightness = !g_settings->link_brightness;
                settings_unlock();
                settings_save_locked(g_settings);
                settings_ui_refresh();
            }
            break;

        case IDM_MON_POWER_OFF:
            if (targetMonId[0]) {
                brightness_adjust_feature(targetMonId, DDC_FEATURE_POWER_MODE, SHORTCUT_SET_TO, 4);
            }
            break;

        case IDM_MON_POWER_ON:
            if (targetMonId[0]) {
                brightness_adjust_feature(targetMonId, DDC_FEATURE_POWER_MODE, SHORTCUT_SET_TO, 1);
            }
            break;

        case IDM_MON_SETTINGS:
            AllowSetForegroundWindow(ASFW_ANY);
            PostMessageW(g_hDaemonWnd, WM_APP_SHOW_SETTINGS_TAB, 2, 0);
            break;
        case IDM_AUTO_MODE:
            if (g_settings) {
                settings_lock();
                g_settings->auto_mode = (g_settings->auto_mode == AUTO_MODE_AUTO ? AUTO_MODE_NONE : AUTO_MODE_AUTO);
                AutoModeType mode = g_settings->auto_mode;
                settings_unlock();

                if (mode == AUTO_MODE_NONE) {
                    taskbar_engine_restore(true);
                }
                settings_save_locked(g_settings);
                settings_ui_refresh();
                if (g_hDaemonWnd) {
                    PostMessageW(g_hDaemonWnd, WM_APP_SYNC_TIMER, 0, 0);
                }
            }
            break;

        case IDM_HIDE_WHEN_FULLSCREEN:
            if (g_settings) {
                settings_lock();
                g_settings->hide_taskbar_when_fullscreen = !g_settings->hide_taskbar_when_fullscreen;
                settings_unlock();
                settings_save_locked(g_settings);
                settings_ui_refresh();
                if (g_hDaemonWnd) {
                    PostMessageW(g_hDaemonWnd, WM_APP_SYNC_TIMER, 0, 0);
                }
            }
            break;

        case IDM_EFFECT_TOGGLE:
            if (g_settings) {
                MAGCOLOREFFECT eff;
                settings_lock();
                g_settings->is_negative_enabled = !g_settings->is_negative_enabled;
                bool enabled = g_settings->is_negative_enabled;
                if (enabled) {
                    mag_get_matrix_for_settings(g_settings->active_color_effect, g_settings, &eff);
                }
                settings_unlock();

                if (g_hDaemonWnd) {
                    PostMessageW(g_hDaemonWnd, WM_APP_APPLY_COLOR_EFFECT, 0, 1);
                }

                settings_save_locked(g_settings);
                settings_ui_refresh();
                if (g_hDaemonWnd) {
                    PostMessageW(g_hDaemonWnd, WM_APP_SYNC_TIMER, 0, 0);
                }
            }
            break;

        case IDM_SETTINGS:
            AllowSetForegroundWindow(ASFW_ANY);
            PostMessageW(g_hDaemonWnd, WM_APP_SHOW_SETTINGS, 0, 0);
            break;

        case IDM_EXIT:
            PostMessageW(g_hDaemonWnd, WM_CLOSE, 0, 0);
            break;

        default: {
            int numInputs = (int)(sizeof(g_inputDefs) / sizeof(g_inputDefs[0]));
            if (cmd >= IDM_MON_INPUT_BASE && cmd < (UINT)(IDM_MON_INPUT_BASE + numInputs) && targetMonId[0]) {
                int idx = (int)(cmd - IDM_MON_INPUT_BASE);
                brightness_adjust_feature(targetMonId, DDC_FEATURE_INPUT_SOURCE, SHORTCUT_SET_TO, (int)g_inputDefs[idx].code);
                break;
            }
            if (cmd >= IDM_EFFECT_CUSTOM_BASE && cmd < IDM_EFFECT_CUSTOM_BASE + MAX_CUSTOM_MATRICES && g_settings) {
                int cidx = (int)(cmd - IDM_EFFECT_CUSTOM_BASE);
                MAGCOLOREFFECT eff;
                settings_lock();
                bool valid = (cidx >= 0 && cidx < g_settings->custom_matrix_count);
                if (valid) {
                    settings_copy_str(g_settings->active_color_effect,
                                      sizeof(g_settings->active_color_effect),
                                      g_settings->custom_matrices[cidx].name);
                    g_settings->is_negative_enabled = true;
                    mag_get_matrix_for_settings(g_settings->active_color_effect, g_settings, &eff);
                }
                settings_unlock();

                if (valid) {
                    if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_APPLY_COLOR_EFFECT, 0, 1);
                    settings_save_locked(g_settings);
                    settings_ui_refresh();
                }
                break;
            }

            int numEffects = (int)(sizeof(g_effectDefs) / sizeof(g_effectDefs[0]));
            for (int i = 0; i < numEffects; i++) {
                if (g_effectDefs[i].id == cmd && g_settings) {
                    MAGCOLOREFFECT eff;
                    settings_lock();
                    strncpy(g_settings->active_color_effect, g_effectDefs[i].effect_name,
                            sizeof(g_settings->active_color_effect) - 1);
                    g_settings->active_color_effect[sizeof(g_settings->active_color_effect) - 1] = '\0';
                    g_settings->is_negative_enabled = true;
                    mag_get_matrix_for_settings(g_settings->active_color_effect, g_settings, &eff);
                    settings_unlock();

                    if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_APPLY_COLOR_EFFECT, 0, 1);
                    settings_save_locked(g_settings);
                    settings_ui_refresh();
                    break;
                }
            }
            break;
        }
    }
}

static void handle_hover_move(HWND hwnd, LPARAM lParam, MenuRow *rows, int rowCount,
                              int *hoveredIdx, bool *trackingLeave, bool isMainPopup) {
    if (!*trackingLeave) {
        TRACKMOUSEEVENT tme;
        memset(&tme, 0, sizeof(tme));
        tme.cbSize = sizeof(tme);
        tme.dwFlags = TME_LEAVE;
        tme.hwndTrack = hwnd;
        TrackMouseEvent(&tme);
        *trackingLeave = true;
    }

    POINT pt = { (short)LOWORD(lParam), (short)HIWORD(lParam) };
    int idx = hit_test_rows(rows, rowCount, pt);
    if (idx != *hoveredIdx) {
        *hoveredIdx = idx;
        InvalidateRect(hwnd, NULL, FALSE);

        if (isMainPopup && idx >= 0) {
            if (rows[idx].id == IDM_SCREEN_EFFECTS_SUBMENU) {
                show_screen_effects_submenu(idx);
            } else if (g_submenuMode == SUBMENU_EFFECTS) {
                submenu_hide();
            }
        }
    }
}

static LRESULT CALLBACK SubmenuWndProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam) {
    switch (uMsg) {
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;

        case WM_MOUSEMOVE:
            handle_hover_move(hwnd, lParam, g_subRows, g_subRowCount, &g_subHovered, &g_subTrackingLeave, false);
            return 0;

        case WM_MOUSELEAVE:
            g_subTrackingLeave = false;
            g_subPressedRow = -1;
            if (g_subHovered != -1) {
                g_subHovered = -1;
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;

        case WM_LBUTTONDOWN: {
            POINT pt = { (short)LOWORD(lParam), (short)HIWORD(lParam) };
            g_subPressedRow = hit_test_rows(g_subRows, g_subRowCount, pt);
            return 0;
        }

        case WM_LBUTTONUP: {
            POINT pt = { (short)LOWORD(lParam), (short)HIWORD(lParam) };
            int idx = hit_test_rows(g_subRows, g_subRowCount, pt);
            int pressed = g_subPressedRow;
            g_subPressedRow = -1;
            if (idx >= 0 && idx == pressed) {
                execute_menu_command(g_subRows[idx].id);
            }
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            draw_popup_surface(hwnd, hdc, g_subRows, g_subRowCount, g_subHovered, g_currentDpi);
            EndPaint(hwnd, &ps);
            return 0;
        }
    }
    return DefWindowProcW(hwnd, uMsg, wParam, lParam);
}

static LRESULT CALLBACK FlyoutWndProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam) {
    switch (uMsg) {
        case WM_ACTIVATE:
            if (LOWORD(wParam) == WA_INACTIVE) {
                HWND hOther = (HWND)lParam;
                /* Only stay open if activation explicitly moved to one of our popup/child windows.
                   Do NOT check GetForegroundWindow() here: during same-process clicks (e.g. clicking
                   the Settings window), GetForegroundWindow() can still report g_hFlyout momentarily. */
                if (hOther != NULL && is_popup_window_or_child(hOther)) {
                    return 0;
                }
                if (((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON)) & 0x8000) != 0) {
                    g_lastDeactivateTick = GetTickCount64();
                }
                flyout_hide();
                return 0;
            }
            break;

        case WM_ACTIVATEAPP:
            if (!wParam) {
                flyout_hide();
                return 0;
            }
            break;

        case WM_APP_FLYOUT_DISMISS:
            flyout_hide();
            return 0;

        case WM_MOUSEMOVE:
            handle_hover_move(hwnd, lParam, g_mainRows, g_mainRowCount, &g_mainHovered, &g_mainTrackingLeave, true);
            return 0;

        case WM_MOUSELEAVE: {
            g_mainTrackingLeave = false;
            g_mainPressedRow = -1;
            if (g_mainHovered != -1) {
                g_mainHovered = -1;
                InvalidateRect(hwnd, NULL, FALSE);
            }
            POINT pt;
            GetCursorPos(&pt);
            HWND w = WindowFromPoint(pt);
            if (w && IsChild(g_hFlyout, w)) {
                submenu_hide();
            }
            return 0;
        }

        case WM_LBUTTONDOWN: {
            if (g_submenuMode == SUBMENU_MONITOR) submenu_hide();
            POINT pt = { (short)LOWORD(lParam), (short)HIWORD(lParam) };
            g_mainPressedRow = hit_test_rows(g_mainRows, g_mainRowCount, pt);
            return 0;
        }

        case WM_LBUTTONUP: {
            POINT pt = { (short)LOWORD(lParam), (short)HIWORD(lParam) };
            int idx = hit_test_rows(g_mainRows, g_mainRowCount, pt);
            int pressed = g_mainPressedRow;
            g_mainPressedRow = -1;
            if (idx >= 0 && idx == pressed) {
                execute_menu_command(g_mainRows[idx].id);
            }
            return 0;
        }

        case WM_COMMAND: {
            UINT id = LOWORD(wParam);
            UINT code = HIWORD(wParam);
            if (id >= IDC_FLYOUT_GEAR_BASE && id < IDC_FLYOUT_GEAR_BASE + MAX_APP_MONITORS && code == BN_CLICKED) {
                show_monitor_submenu((int)(id - IDC_FLYOUT_GEAR_BASE));
                return 0;
            }
            break;
        }

        case WM_DRAWITEM: {
            DRAWITEMSTRUCT *dis = (DRAWITEMSTRUCT *)lParam;
            if (dis && dis->CtlID >= IDC_FLYOUT_GEAR_BASE && dis->CtlID < IDC_FLYOUT_GEAR_BASE + MAX_APP_MONITORS) {
                HDC hdc = dis->hDC;
                RECT rc = dis->rcItem;
                bool active = ((dis->itemState & ODS_SELECTED) != 0) ||
                              ((dis->itemState & ODS_FOCUS) != 0);
                FillRect(hdc, &rc, g_hBgBrush);
                if (active) {
                    int rad = ui_dip(4, g_currentDpi);
                    HBRUSH oldB = (HBRUSH)SelectObject(hdc, g_hHoverBrush);
                    HPEN oldP = (HPEN)SelectObject(hdc, g_hHoverPen);
                    RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, rad, rad);
                    SelectObject(hdc, oldP);
                    SelectObject(hdc, oldB);
                }

                int cx = (rc.left + rc.right) / 2;
                int cy = (rc.top + rc.bottom) / 2;
                int rTooth = ui_dip(6, g_currentDpi);
                int rDiag = ui_dip(4, g_currentDpi);
                int rBody = ui_dip(4, g_currentDpi);
                int rHole = ui_dip(2, g_currentDpi);
                if (rTooth < 4) rTooth = 4;
                if (rBody < 3) rBody = 3;

                HPEN oldP = (HPEN)SelectObject(hdc, g_hGlyphPen);
                MoveToEx(hdc, cx - rTooth, cy, NULL); LineTo(hdc, cx + rTooth + 1, cy);
                MoveToEx(hdc, cx, cy - rTooth, NULL); LineTo(hdc, cx, cy + rTooth + 1);
                MoveToEx(hdc, cx - rDiag, cy - rDiag, NULL); LineTo(hdc, cx + rDiag + 1, cy + rDiag + 1);
                MoveToEx(hdc, cx - rDiag, cy + rDiag, NULL); LineTo(hdc, cx + rDiag + 1, cy - rDiag - 1);

                HBRUSH hBodyBr = CreateSolidBrush(g_textColor);
                HBRUSH oldB = (HBRUSH)SelectObject(hdc, hBodyBr);
                SelectObject(hdc, GetStockObject(NULL_PEN));
                Ellipse(hdc, cx - rBody, cy - rBody, cx + rBody + 1, cy + rBody + 1);
                SelectObject(hdc, g_hBgBrush);
                Ellipse(hdc, cx - rHole, cy - rHole, cx + rHole + 1, cy + rHole + 1);
                SelectObject(hdc, oldB);
                SelectObject(hdc, oldP);
                DeleteObject(hBodyBr);
                return TRUE;
            }
            break;
        }

        case WM_HSCROLL: {
            submenu_hide();
            if (LOWORD(wParam) == SB_ENDSCROLL) {
                return 0;
            }
            HWND hTrack = (HWND)lParam;
            if (hTrack) {
                int mon_idx = (int)GetWindowLongPtrW(hTrack, GWLP_USERDATA);
                int pos = (int)SendMessageW(hTrack, TBM_GETPOS, 0, 0);
                brightness_set_direct(mon_idx, pos);
            }
            return 0;
        }

        case WM_CTLCOLORSTATIC: {
            HDC hdc = (HDC)wParam;
            HWND hCtrl = (HWND)lParam;
            SetBkMode(hdc, TRANSPARENT);
            SetBkColor(hdc, g_bgColor);

            bool isVal = false;
            for (int i = 0; i < g_controlCount; i++) {
                if (g_controls[i].hLabelVal == hCtrl) {
                    isVal = true;
                    break;
                }
            }

            SetTextColor(hdc, isVal ? g_subTextColor : g_textColor);
            return (LRESULT)g_hBgBrush;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            draw_popup_surface(hwnd, hdc, g_mainRows, g_mainRowCount, g_mainHovered, g_currentDpi);
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) {
                if (g_hSubmenu && IsWindowVisible(g_hSubmenu)) {
                    submenu_hide();
                } else {
                    flyout_hide();
                }
                return 0;
            }
            break;

        case WM_DESTROY:
            clear_controls();
            return 0;
    }

    return DefWindowProcW(hwnd, uMsg, wParam, lParam);
}

void flyout_init(HINSTANCE hInstance, HWND hDaemonWnd, AppSettings *settings) {
    g_hInstance = hInstance;
    g_hDaemonWnd = hDaemonWnd;
    g_settings = settings;

    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.lpfnWndProc = FlyoutWndProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = FLYOUT_CLASS_NAME;
    wc.hbrBackground = NULL;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    RegisterClassExW(&wc);

    WNDCLASSEXW wcs;
    memset(&wcs, 0, sizeof(wcs));
    wcs.cbSize = sizeof(WNDCLASSEXW);
    wcs.lpfnWndProc = SubmenuWndProc;
    wcs.hInstance = hInstance;
    wcs.lpszClassName = SUBMENU_CLASS_NAME;
    wcs.hbrBackground = NULL;
    wcs.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    RegisterClassExW(&wcs);
}

void flyout_cleanup(void) {
    flyout_remove_mouse_hook();
    if (g_hSubmenu) {
        DestroyWindow(g_hSubmenu);
        g_hSubmenu = NULL;
    }
    if (g_hFlyout) {
        DestroyWindow(g_hFlyout);
        g_hFlyout = NULL;
    }
    if (g_hFontNormal) {
        DeleteObject(g_hFontNormal);
        g_hFontNormal = NULL;
    }
    if (g_hFontBold) {
        DeleteObject(g_hFontBold);
        g_hFontBold = NULL;
    }
    if (g_hBgBrush) {
        DeleteObject(g_hBgBrush);
        g_hBgBrush = NULL;
    }
    if (g_hHoverBrush) {
        DeleteObject(g_hHoverBrush);
        g_hHoverBrush = NULL;
    }
    if (g_hSepPen)    { DeleteObject(g_hSepPen);    g_hSepPen = NULL; }
    if (g_hGlyphPen)  { DeleteObject(g_hGlyphPen);  g_hGlyphPen = NULL; }
    if (g_hHoverPen)  { DeleteObject(g_hHoverPen);  g_hHoverPen = NULL; }
    if (g_hBorderPen) { DeleteObject(g_hBorderPen); g_hBorderPen = NULL; }
    g_themeInitialized = false;
    g_fontDpi = 0;
    g_penDpi = 0;
    UnregisterClassW(SUBMENU_CLASS_NAME, g_hInstance);
    UnregisterClassW(FLYOUT_CLASS_NAME, g_hInstance);
}

bool flyout_is_visible(void) {
    return g_hFlyout && IsWindowVisible(g_hFlyout);
}

bool flyout_consume_recent_dismiss(ULONGLONG window_ms) {
    if (g_lastDeactivateTick == 0) return false;
    bool hit = (GetTickCount64() - g_lastDeactivateTick) <= window_ms;
    g_lastDeactivateTick = 0;
    return hit;
}

void flyout_hide(void) {
    flyout_remove_mouse_hook();
    g_mainPressedRow = -1;
    g_subPressedRow = -1;
    submenu_hide();
    if (g_hFlyout && IsWindowVisible(g_hFlyout)) {
        ShowWindow(g_hFlyout, SW_HIDE);
    }
    g_mainHovered = -1;
    g_mainTrackingLeave = false;
}

void flyout_update_values(void) {
    if (!flyout_is_visible()) return;
    bool pts = false;
    bool scale_mode = false;
    if (g_settings) {
        settings_lock();
        pts = g_settings->use_points_for_brightness;
        scale_mode = g_settings->scale_clamped_brightness;
        settings_unlock();
    }

    for (int i = 0; i < g_controlCount; i++) {
        MonitorInfo info;
        if (brightness_get_info(g_controls[i].monitor_index, &info)) {
            int ui_val = brightness_hw_to_ui(info.current_brightness, info.clamp_min, info.clamp_max, scale_mode);
            if (g_controls[i].hTrackbar) {
                SendMessageW(g_controls[i].hTrackbar, TBM_SETPOS, TRUE, ui_val);
            }
            if (g_controls[i].hLabelVal) {
                wchar_t buf[32];
                ui_format_brightness_text(ui_val, pts, buf, sizeof(buf) / sizeof(wchar_t));
                SetWindowTextW(g_controls[i].hLabelVal, buf);
            }
        }
    }
}

typedef struct {
    DWORD cbSize;
    HWND hWnd;
    UINT uID;
    GUID guidItem;
} TRAY_IDENTIFIER;

void flyout_show(HWND hTrayWnd, UINT icon_uid) {
    (void)hTrayWnd;
    ensure_common_controls();
    submenu_hide();

    bool gotIconRect = false;
    RECT rcIcon;
    memset(&rcIcon, 0, sizeof(rcIcon));
    POINT anchorPt;
    GetCursorPos(&anchorPt);

    HMODULE hShell32 = GetModuleHandleW(L"shell32.dll");
    if (hShell32) {
        typedef HRESULT (WINAPI *Shell_NotifyIconGetRectFn)(const TRAY_IDENTIFIER*, RECT*);
        Shell_NotifyIconGetRectFn fnGetRect = (Shell_NotifyIconGetRectFn)(void *)GetProcAddress(hShell32, "Shell_NotifyIconGetRect");
        if (fnGetRect) {
            TRAY_IDENTIFIER nid;
            memset(&nid, 0, sizeof(nid));
            nid.cbSize = sizeof(nid);
            nid.hWnd = g_hDaemonWnd;
            nid.uID = (icon_uid != 0) ? icon_uid : 1;
            HRESULT hr = fnGetRect(&nid, &rcIcon);
            if (SUCCEEDED(hr) && !IsRectEmpty(&rcIcon) && MonitorFromRect(&rcIcon, MONITOR_DEFAULTTONULL) != NULL) {
                anchorPt.x = (rcIcon.left + rcIcon.right) / 2;
                anchorPt.y = (rcIcon.top + rcIcon.bottom) / 2;
                gotIconRect = true;
            }
        }
    }

    HMONITOR hMon = MonitorFromPoint(anchorPt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(hMon, &mi)) {
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &mi.rcWork, 0);
    }

    /* Destroy existing child controls BEFORE deleting GDI font/brush handles */
    clear_controls();
    g_mainPressedRow = -1;
    g_subPressedRow = -1;
    g_lastDeactivateTick = 0;

    UINT dpi = ui_get_monitor_dpi(hMon);
    g_currentDpi = dpi;
    update_theme_colors(dpi);
    create_fonts(dpi);

    int count = brightness_get_count();
    int briCount = 0;
    for (int i = 0; i < count; i++) {
        MonitorInfo info;
        if (brightness_get_info(i, &info) && info.supports_brightness) {
            briCount++;
        }
    }

    int width = ui_dip(268, dpi);
    int sliderBlockH = ui_dip(52, dpi);
    int curY = ui_dip(8, dpi);

    g_mainRowCount = 0;
    g_mainHovered = -1;

    bool autoChecked = false;
    bool fsChecked = false;
    bool pts = false;
    bool linkChecked = false;
    bool scaleClamped = false;
    if (g_settings) {
        settings_lock();
        autoChecked = (g_settings->auto_mode == AUTO_MODE_AUTO);
        fsChecked = g_settings->hide_taskbar_when_fullscreen;
        pts = g_settings->use_points_for_brightness;
        linkChecked = g_settings->link_brightness;
        scaleClamped = g_settings->scale_clamped_brightness;
        settings_unlock();
    }

    int slidersStartY = curY;
    if (briCount > 0) {
        curY += briCount * sliderBlockH;
        if (briCount > 1) {
            add_menu_row(g_mainRows, &g_mainRowCount, IDM_LINK_BRIGHTNESS, L"Link Brightness",
                         false, linkChecked, false, false, width, &curY, dpi);
        }
        add_menu_row(g_mainRows, &g_mainRowCount, 0, NULL, true, false, false, false, width, &curY, dpi);
    }

    add_menu_row(g_mainRows, &g_mainRowCount, IDM_AUTO_MODE, L"Auto Mode",
                 false, autoChecked, false, false, width, &curY, dpi);
    add_menu_row(g_mainRows, &g_mainRowCount, IDM_HIDE_WHEN_FULLSCREEN, L"Hide when Fullscreen",
                 false, fsChecked, false, false, width, &curY, dpi);
    add_menu_row(g_mainRows, &g_mainRowCount, 0, NULL, true, false, false, false, width, &curY, dpi);
    add_menu_row(g_mainRows, &g_mainRowCount, IDM_SCREEN_EFFECTS_SUBMENU, L"Screen Effects",
                 false, false, false, true, width, &curY, dpi);
    add_menu_row(g_mainRows, &g_mainRowCount, 0, NULL, true, false, false, false, width, &curY, dpi);
    add_menu_row(g_mainRows, &g_mainRowCount, IDM_SETTINGS, L"Settings...",
                 false, false, true, false, width, &curY, dpi);
    add_menu_row(g_mainRows, &g_mainRowCount, IDM_EXIT, L"Exit",
                 false, false, false, false, width, &curY, dpi);

    int total_height = curY + ui_dip(6, dpi);

    if (!g_hFlyout) {
        g_hFlyout = CreateWindowExW(
            WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
            FLYOUT_CLASS_NAME,
            L"SmartTaskbar++ Menu",
            WS_POPUP | WS_CLIPCHILDREN,
            CW_USEDEFAULT, CW_USEDEFAULT, width, total_height,
            NULL, NULL, g_hInstance, NULL
        );
        daemon_log("flyout_show: CreateWindowExW g_hFlyout=%p err=%lu", (void*)g_hFlyout, g_hFlyout ? 0 : GetLastError());
        if (!g_hFlyout) return;
    }
    ui_apply_dwm_popup_style(g_hFlyout, g_isDarkTheme);

    int gap = ui_dip(8, dpi);
    int margin = ui_dip(8, dpi);
    int posX, posY;
    if (gotIconRect) {
        posX = anchorPt.x - width / 2;
        posY = rcIcon.top - total_height - gap;
        if (posY < mi.rcWork.top + margin) {
            posY = rcIcon.bottom + gap;
        }
    } else {
        posX = anchorPt.x - width / 2;
        posY = anchorPt.y - total_height - gap;
        if (posY > mi.rcWork.bottom - total_height - margin) {
            posY = mi.rcWork.bottom - total_height - margin;
        }
    }

    if (posX + width > mi.rcWork.right - margin) posX = mi.rcWork.right - width - margin;
    if (posX < mi.rcWork.left + margin) posX = mi.rcWork.left + margin;
    if (posY + total_height > mi.rcWork.bottom - margin) posY = mi.rcWork.bottom - total_height - margin;
    if (posY < mi.rcWork.top + margin) posY = mi.rcWork.top + margin;

    SetWindowPos(g_hFlyout, HWND_TOPMOST, posX, posY, width, total_height, SWP_NOACTIVATE);

    int padX = ui_dip(14, dpi);
    int sliderY = slidersStartY;
    for (int i = 0; i < count && g_controlCount < MAX_APP_MONITORS; i++) {
        MonitorInfo info;
        if (!brightness_get_info(i, &info) || !info.supports_brightness) continue;

        int valW = ui_dip(48, dpi);
        int gearW = ui_dip(20, dpi);
        int gearGap = ui_dip(4, dpi);
        int labelW = width - padX * 2 - valW - gearW - gearGap;

        wchar_t labelBuf[192];
        if (info.is_internal && !info.nickname[0] &&
            _wcsicmp(info.display_name, L"Built-in Display") != 0) {
            swprintf(labelBuf, 192, L"Built-in: %ls", info.display_name);
        } else {
            wcsncpy(labelBuf, info.display_name, 191);
            labelBuf[191] = L'\0';
        }

        HWND hName = CreateWindowExW(
            0, L"STATIC", labelBuf,
            WS_CHILD | WS_VISIBLE | SS_LEFT | SS_ENDELLIPSIS,
            padX, sliderY, labelW, ui_dip(18, dpi),
            g_hFlyout, NULL, g_hInstance, NULL
        );
        SendMessageW(hName, WM_SETFONT, (WPARAM)g_hFontNormal, TRUE);

        HWND hBtnGear = CreateWindowExW(
            0, L"BUTTON", L"",
            WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
            padX + labelW + gearGap, sliderY - ui_dip(1, dpi), gearW, ui_dip(20, dpi),
            g_hFlyout, (HMENU)(UINT_PTR)(IDC_FLYOUT_GEAR_BASE + g_controlCount), g_hInstance, NULL
        );

        int uiVal = brightness_hw_to_ui(info.current_brightness, info.clamp_min, info.clamp_max, scaleClamped);
        wchar_t valBuf[32];
        ui_format_brightness_text(uiVal, pts, valBuf, sizeof(valBuf) / sizeof(wchar_t));
        HWND hVal = CreateWindowExW(
            0, L"STATIC", valBuf,
            WS_CHILD | WS_VISIBLE | SS_RIGHT,
            padX + labelW + gearGap + gearW, sliderY, valW, ui_dip(18, dpi),
            g_hFlyout, NULL, g_hInstance, NULL
        );
        SendMessageW(hVal, WM_SETFONT, (WPARAM)g_hFontBold, TRUE);

        DWORD trackStyle = WS_CHILD | WS_VISIBLE | WS_TABSTOP | TBS_HORZ | TBS_NOTICKS;
        bool showRange = (!scaleClamped && (info.clamp_min > 0 || info.clamp_max < 100));
        if (showRange) trackStyle |= TBS_ENABLESELRANGE;

        HWND hTrack = CreateWindowExW(
            0, TRACKBAR_CLASSW, L"",
            trackStyle,
            padX - ui_dip(4, dpi), sliderY + ui_dip(20, dpi), width - padX * 2 + ui_dip(8, dpi), ui_dip(26, dpi),
            g_hFlyout, NULL, g_hInstance, NULL
        );

        SendMessageW(hTrack, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
        if (showRange) {
            SendMessageW(hTrack, TBM_SETSEL, TRUE, MAKELONG(info.clamp_min, info.clamp_max));
        }
        SendMessageW(hTrack, TBM_SETPOS, TRUE, uiVal);
        SendMessageW(hTrack, TBM_SETPAGESIZE, 0, 5);
        SetWindowLongPtrW(hTrack, GWLP_USERDATA, (LONG_PTR)i);
        ui_attach_jump_slider(hTrack);

        g_controls[g_controlCount].hLabelName = hName;
        g_controls[g_controlCount].hBtnGear = hBtnGear;
        g_controls[g_controlCount].hLabelVal = hVal;
        g_controls[g_controlCount].hTrackbar = hTrack;
        g_controls[g_controlCount].monitor_index = i;
        g_controlCount++;

        sliderY += sliderBlockH;
    }

    AllowSetForegroundWindow(ASFW_ANY);
    SetWindowPos(g_hFlyout, HWND_TOPMOST, posX, posY, width, total_height, SWP_SHOWWINDOW);
    BOOL fg = SetForegroundWindow(g_hFlyout);
    if (!fg) {
        SetActiveWindow(g_hFlyout);
    }
    flyout_install_mouse_hook();
    InvalidateRect(g_hFlyout, NULL, TRUE);
    UpdateWindow(g_hFlyout);
    daemon_log("flyout_show: unified menu at (%d,%d,%d,%d) monitors=%d rows=%d fg=%d dpi=%u",
               posX, posY, width, total_height, count, g_mainRowCount, fg, dpi);
}

void flyout_toggle(HWND hTrayWnd, UINT icon_uid) {
    if (flyout_is_visible()) {
        flyout_hide();
    } else {
        flyout_show(hTrayWnd, icon_uid);
    }
}
