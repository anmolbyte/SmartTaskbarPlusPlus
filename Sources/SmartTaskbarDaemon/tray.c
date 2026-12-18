#define _CRT_SECURE_NO_WARNINGS
#include "tray.h"
#include "resource.h"
#include "magnification_effect.h"
#include "taskbar_engine.h"
#include "flyout.h"
#include "brightness.h"
#include "settings_ui.h"
#include "ui_common.h"
#include <shellapi.h>
#include <stdio.h>

void daemon_log(const char *fmt, ...);

static NOTIFYICONDATAW g_nid;
static HWND g_hwnd = NULL;
static HINSTANCE g_hInstance = NULL;
static UINT g_uTaskbarRestartMsg = 0;

UINT tray_get_taskbar_restart_msg(void) {
    return g_uTaskbarRestartMsg;
}

static HICON get_tray_icon(void) {
    int iconId = ui_is_system_light_theme() ? IDI_LOGO_BLACK : IDI_LOGO_WHITE;
    return (HICON)LoadImageW(g_hInstance, MAKEINTRESOURCEW(iconId), IMAGE_ICON,
                             GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON),
                             LR_DEFAULTCOLOR);
}

static ULONGLONG g_lbuttonSuppressTick = 0;
static ULONGLONG g_rbuttonSuppressTick = 0;

void tray_update_icon(void) {
    if (!g_hwnd || !g_nid.hWnd) return;
    HICON hNewIcon = get_tray_icon();
    if (!hNewIcon) return;
    HICON hOldIcon = g_nid.hIcon;
    g_nid.hIcon = hNewIcon;
    g_nid.uFlags = NIF_ICON;
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
    if (hOldIcon) DestroyIcon(hOldIcon);
}

void tray_init(HWND hwnd, HINSTANCE hInstance) {
    g_hwnd = hwnd;
    g_hInstance = hInstance;
    g_uTaskbarRestartMsg = RegisterWindowMessageW(L"TaskbarCreated");

    if (g_nid.hIcon) {
        DestroyIcon(g_nid.hIcon);
        g_nid.hIcon = NULL;
    }

    memset(&g_nid, 0, sizeof(NOTIFYICONDATAW));
    g_nid.cbSize = sizeof(NOTIFYICONDATAW);
    g_nid.hWnd = hwnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    g_nid.uCallbackMessage = WM_APP_TRAYMSG;
    g_nid.hIcon = get_tray_icon();
    wcsncpy(g_nid.szTip, L"SmartTaskbar++", sizeof(g_nid.szTip) / sizeof(wchar_t) - 1);

    BOOL res = FALSE;
    for (int attempt = 0; attempt < 5; attempt++) {
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        res = Shell_NotifyIconW(NIM_ADD, &g_nid);
        daemon_log("tray_init: attempt %d, hIcon=%p, NIM_ADD result=%d, GetLastError=%lu",
                   attempt + 1, (void *)g_nid.hIcon, res, GetLastError());
        if (res) break;
        Sleep(200);
    }
}

void tray_cleanup(void) {
    if (g_nid.hWnd) {
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        if (g_nid.hIcon) {
            DestroyIcon(g_nid.hIcon);
            g_nid.hIcon = NULL;
        }
        g_nid.hWnd = NULL;
    }
}

void tray_launch_settings(HWND hwnd) {
    settings_ui_show(hwnd);
}

bool tray_show_update_balloon(const wchar_t *title, const wchar_t *message) {
    if (!g_hwnd || !g_nid.hWnd || !title || !message) return false;
    NOTIFYICONDATAW nid;
    memset(&nid, 0, sizeof(nid));
    nid.cbSize = sizeof(nid);
    nid.hWnd = g_hwnd;
    nid.uID = g_nid.uID;
    nid.uFlags = NIF_INFO;
    nid.dwInfoFlags = NIIF_INFO | NIIF_RESPECT_QUIET_TIME;
    wcsncpy(nid.szInfoTitle, title, (sizeof(nid.szInfoTitle) / sizeof(wchar_t)) - 1);
    wcsncpy(nid.szInfo, message, (sizeof(nid.szInfo) / sizeof(wchar_t)) - 1);
    return Shell_NotifyIconW(NIM_MODIFY, &nid) != FALSE;
}

static void record_tray_button_down(bool is_right) {
    ULONGLONG *pSuppress = is_right ? &g_rbuttonSuppressTick : &g_lbuttonSuppressTick;
    *pSuppress = (flyout_is_visible() || flyout_consume_recent_dismiss(250))
        ? GetTickCount64() : 0;
}

static void handle_tray_click(HWND hwnd, AppSettings *settings, bool is_right) {
    if (!settings) return;
    ULONGLONG *pSuppress = is_right ? &g_rbuttonSuppressTick : &g_lbuttonSuppressTick;

    settings_lock();
    TrayClickAction act = is_right ? settings->right_click_action : settings->click_action;
    settings_unlock();

    daemon_log("tray: %s (action=%d)", is_right ? "WM_RBUTTONUP" : "WM_LBUTTONUP", (int)act);

    if (act == CLICK_ACTION_OPEN_MENU) {
        ULONGLONG downTick = *pSuppress;
        *pSuppress = 0;
        if ((downTick != 0 && (GetTickCount64() - downTick) <= 1500ULL) ||
            flyout_consume_recent_dismiss(250)) {
            flyout_hide();
            daemon_log("tray: %s suppressed reopen after dismiss", is_right ? "WM_RBUTTONUP" : "WM_LBUTTONUP");
            return;
        }
        SetForegroundWindow(hwnd);
        flyout_toggle(hwnd);
        PostMessageW(hwnd, WM_NULL, 0, 0);
        return;
    }

    *pSuppress = 0;

    settings_lock();
    act = is_right ? settings->right_click_action : settings->click_action;
    bool changed = false;
    bool apply_color = false;
    bool restore_color = false;
    bool restore_tb = false;
    bool hide_tb = false;

    switch (act) {
        case CLICK_ACTION_TOGGLE_INVERSION:
            settings->is_negative_enabled = !settings->is_negative_enabled;
            apply_color = settings->is_negative_enabled;
            restore_color = !settings->is_negative_enabled;
            changed = true;
            break;

        case CLICK_ACTION_TOGGLE_AUTO_MODE:
            settings->auto_mode = (settings->auto_mode == AUTO_MODE_AUTO ? AUTO_MODE_NONE : AUTO_MODE_AUTO);
            if (settings->auto_mode == AUTO_MODE_NONE) {
                restore_tb = true;
            }
            changed = true;
            break;

        case CLICK_ACTION_SET_SHOW_MODE:
            settings->auto_mode = AUTO_MODE_NONE;
            restore_tb = true;
            changed = true;
            break;

        case CLICK_ACTION_SET_HIDE_MODE:
            settings->auto_mode = AUTO_MODE_NONE;
            hide_tb = true;
            changed = true;
            break;

        case CLICK_ACTION_NONE:
        default:
            break;
    }

    MAGCOLOREFFECT eff;
    if (apply_color) {
        mag_get_matrix_for_settings(settings->active_color_effect, settings, &eff);
    }
    settings_unlock();

    if (apply_color) {
        mag_apply_matrix(&eff);
    } else if (restore_color) {
        mag_restore_default();
    }
    if (restore_tb) {
        taskbar_engine_restore(true);
    } else if (hide_tb) {
        taskbar_engine_restore(false);
    }

    if (changed) {
        settings_save_locked(settings);
        settings_ui_refresh();
        if (g_hwnd) {
            PostMessageW(g_hwnd, WM_APP_SYNC_TIMER, 0, 0);
        }
    }
}

void tray_on_message(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam, AppSettings *settings) {
    (void)wParam;
    if (g_uTaskbarRestartMsg != 0 && uMsg == g_uTaskbarRestartMsg) {
        tray_init(hwnd, g_hInstance);
        return;
    }

    if (uMsg == WM_APP_TRAYMSG) {
        switch (LOWORD(lParam)) {
            case WM_LBUTTONDOWN:
                record_tray_button_down(false);
                break;
            case WM_LBUTTONUP:
                handle_tray_click(hwnd, settings, false);
                break;
            case WM_RBUTTONDOWN:
                record_tray_button_down(true);
                break;
            case WM_RBUTTONUP:
                handle_tray_click(hwnd, settings, true);
                break;
            case NIN_BALLOONUSERCLICK:
                daemon_log("tray: NIN_BALLOONUSERCLICK -> opening pending update");
                PostMessageW(hwnd, WM_APP_UPDATE_BALLOON_CLICK, 0, 0);
                break;
            default:
                break;
        }
    }
}
