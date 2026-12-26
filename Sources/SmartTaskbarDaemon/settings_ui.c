#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <winhttp.h>
#include <math.h>
#include "json_util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "settings_ui.h"
#include "brightness.h"
#include "hotkeys.h"
#include "magnification_effect.h"
#include "taskbar_engine.h"
#include "updater.h"
#include "tray.h"
#include "flyout.h"
#include "ui_common.h"
#include "resource.h"

void daemon_log(const char *fmt, ...);

#define SETTINGS_WND_CLASS   L"SmartTaskbar_Settings_Class"
#define PAGE_WND_CLASS       L"SmartTaskbar_SettingsPage_Class"
#define HOTKEYBOX_CLASS      L"SmartTaskbar_HotkeyBox_Class"

#define WM_APP_UI_REBUILD_TAB    (WM_APP + 20)

#define IDT_THRESHOLD_SAVE  101
#define IDT_NICKNAME_SAVE   102
#define IDT_HK_VAL_SAVE     103
#define IDT_MON_SIZE_SAVE   104
#define IDT_MON_CLAMP_SAVE  105
#define IDT_IDLE_SAVE       106
#define IDT_SCHED_SAVE      107
#define IDT_SOLAR_SAVE      108
#define IDT_CLR_TEMP_SAVE   109

#ifndef EM_SETCUEBANNER
#define EM_SETCUEBANNER     0x1501
#endif

/* Notification code sent by HotkeyInputBox via WM_COMMAND */
#define HN_CHANGED 0x100

/* Control IDs */
#define IDC_GEN_AUTO_MODE        1001
#define IDC_GEN_FULLSCREEN       1002
#define IDC_GEN_SHOW_EXIT        1003
#define IDC_GEN_STARTUP          1004
#define IDC_GEN_DISABLE_LARGE    1005
#define IDC_GEN_CLICK_COMBO      1006
#define IDC_GEN_THRESH_LABEL     1007
#define IDC_GEN_THRESH_SLIDER    1008
#define IDC_GEN_DETECT_COMBO     1009
#define IDC_GEN_THRESH_DETECTED  1010
#define IDC_GEN_RIGHT_CLICK_COMBO 1011
#define IDC_GEN_PER_MON           1012
#define IDC_GEN_FILTER_MODE       1013
#define IDC_GEN_FILTER_LIST       1014
#define IDC_GEN_FILTER_EDIT       1015
#define IDC_GEN_FILTER_ADD        1016
#define IDC_GEN_FILTER_REMOVE     1017
#define IDC_GEN_FILTER_BROWSE     1018
#define IDC_GEN_FILTER_PICK       1019
#define IDC_GEN_CLICK_EFFECT_COMBO 1020
#define IDC_GEN_RIGHT_CLICK_EFFECT_COMBO 1021

#define IDC_CLR_ENABLE           2001
#define IDC_CLR_THEME_LIST       2002
#define IDC_CLR_NEW_CUSTOM       2003
#define IDC_CLR_CLONE_CUSTOM     2004
#define IDC_CLR_DEL_CUSTOM       2005
#define IDC_CLR_MAT_NAME         2006
#define IDC_CLR_MAT_SAVE         2007
#define IDC_CLR_MAT_RESET        2008
#define IDC_CLR_TEMP_ENABLE      2009
#define IDC_CLR_TEMP_SLIDER      2010
#define IDC_CLR_TEMP_LABEL       2011
#define IDC_CLR_SMOOTH           2012
#define IDC_CLR_SMOOTH_MS        2017
#define IDC_CLR_PAUSE_LIST       2013
#define IDC_CLR_PAUSE_EDIT       2014
#define IDC_CLR_PAUSE_ADD        2015
#define IDC_CLR_PAUSE_REMOVE     2016
#define IDC_CLR_PAUSE_BROWSE     2018
#define IDC_CLR_PAUSE_PICK       2019
#define IDC_CLR_CELL_BASE        2100

#define IDC_SOL_ENABLE           8001
#define IDC_SOL_LAT_EDIT         8002
#define IDC_SOL_LON_EDIT         8003
#define IDC_SOL_DETECT_BTN       8004
#define IDC_SOL_TIMES_LABEL      8005
#define IDC_SOL_CTRL_BRI         8006
#define IDC_SOL_DAY_BRI_SLIDER   8007
#define IDC_SOL_DAY_BRI_LABEL    8008
#define IDC_SOL_NIGHT_BRI_SLIDER 8009
#define IDC_SOL_NIGHT_BRI_LABEL  8010
#define IDC_SOL_CTRL_K           8011
#define IDC_SOL_DAY_K_SLIDER     8012
#define IDC_SOL_DAY_K_LABEL      8013
#define IDC_SOL_NIGHT_K_SLIDER   8014
#define IDC_SOL_NIGHT_K_LABEL    8015
#define IDC_SOL_TRANS_EDIT       8016
#define IDC_SOL_TRANS_UD         8017
#define IDC_SOL_SCHED_ENABLE     8020
#define IDC_SOL_SCHED_ADD        8021
#define IDC_SOL_SCHED_EN_BASE    8030
#define IDC_SOL_SCHED_HR_BASE    8050
#define IDC_SOL_SCHED_MIN_BASE   8070
#define IDC_SOL_SCHED_K_BASE     8090
#define IDC_SOL_SCHED_DEL_BASE   8110

/* Icon Tab */
#define IDC_ICON_ADD             9001
#define IDC_ICON_MUTED_LABEL     9002
#define IDC_ICON_METRIC_BASE     9010
#define IDC_ICON_MON_BASE        9030
#define IDC_ICON_COLOR_BASE      9050
#define IDC_ICON_FONT_BASE       9070
#define IDC_ICON_DEL_BASE        9090
#define IDC_ICON_HIDE_BASE       9110
#define IDC_ICON_LCLICK_BASE     9130
#define IDC_ICON_RCLICK_BASE     9150
#define IDC_ICON_LEFFECT_BASE    9170
#define IDC_ICON_REFFECT_BASE    9190

#define IDC_BRI_UNIT_COMBO       3001
#define IDC_BRI_ADD_HOTKEY       3002
#define IDC_BRI_LINK_CHECK       3003
#define IDC_BRI_CLAMP_MODE       3004

#define IDC_MON_NICK_BASE        3100
#define IDC_MON_SLIDER_BASE      3150
#define IDC_MON_VAL_BASE         3200
#define IDC_MON_REMOVE_BASE      3250
#define IDC_MON_SIZE_BASE        4300
#define IDC_MON_MIN_BASE         4400
#define IDC_MON_MAX_BASE         4450

#define IDC_HK_BOX_BASE          3300
#define IDC_HK_CLEAR_BASE        3400
#define IDC_HK_DELETE_BASE       3500
#define IDC_HK_TARGET_BASE       3600
#define IDC_HK_ACTION_BASE       3700
#define IDC_HK_VAL_BASE          3800
#define IDC_HK_UPDOWN_BASE       3880
#define IDC_HK_UNIT_BASE         3950
#define IDC_HK_FEATURE_BASE      4100
#define IDC_HK_POWER_BASE        4200
#define IDC_HK_INPUT_CUSTOM_BASE 4500

#define IDC_IDLE_ENABLE          7001
#define IDC_IDLE_TIME_EDIT       7002
#define IDC_IDLE_TIME_UD         7003
#define IDC_IDLE_UNIT_COMBO      7004
#define IDC_IDLE_LEVEL_SLIDER    7005
#define IDC_IDLE_LEVEL_LABEL     7006
#define IDC_SCHED_ENABLE         7010
#define IDC_SCHED_ADD            7011
#define IDC_SCHED_EN_BASE        7100
#define IDC_SCHED_DEL_BASE       7120
#define IDC_SCHED_HR_BASE        7140
#define IDC_SCHED_HR_UD_BASE     7160
#define IDC_SCHED_MIN_BASE       7180
#define IDC_SCHED_MIN_UD_BASE    7200
#define IDC_SCHED_BRI_BASE       7220
#define IDC_SCHED_BRI_UD_BASE    7240
#define IDC_SCHED_TGT_BASE       7260
#define IDC_SCHED_FX_BASE        7280

#define IDC_UPD_AUTO_CHECK       5001
#define IDC_UPD_FREQ_COMBO       5002
#define IDC_UPD_CHECK_NOW        5003
#define IDC_UPD_LAST_LABEL       5004
#define IDC_UPD_PRERELEASE       5005
#define IDC_UPD_SHOW_NOTIFY      5006
#define IDC_UPD_AUTO_INSTALL     5007
#define IDC_UPD_SHOW_BADGE       5008

#define IDC_IMP_EXPORT_BTN       6001
#define IDC_IMP_IMPORT_BTN       6002
#define IDC_IMP_RESET_BTN        6003
#define IDC_IMP_OPEN_DIR         6004
#define IDC_IMP_STATUS           6005
#define IDC_IMP_PATH_EDIT        6006

#define NUM_SETTINGS_TABS        8

typedef struct {
    char hardware_id[128];
    bool is_connected;
    bool supports_brightness;
    int clamp_min;
    int clamp_max;
    HWND hNickEdit;
    HWND hSizeEdit;
    HWND hMinEdit;
    HWND hMaxEdit;
    HWND hSlider;
    HWND hValLabel;
    HWND hRemoveBtn;
} MonRowCtrls;

typedef struct {
    int rule_index;
    char rule_id[64];
    HWND hHotkeyBox;
    HWND hClearBtn;
    HWND hStatusLabel;
    HWND hDeleteBtn;
    HWND hFeatureCombo;
    HWND hTargetCombo;
    HWND hActionCombo;
    HWND hValEdit;
    HWND hUpDown;
    HWND hUnitCombo;
    HWND hPowerCombo;
    HWND hInputCustomEdit;
    char extra_target_id[128]; /* Only used if rule targets an unknown/deleted monitor */
    int target_count;
} HotkeyCardCtrls;

#define MAX_SCHED_FX_ITEMS (2 + 16 + MAX_CUSTOM_MATRICES)

typedef struct {
    char rule_id[64];
    HWND hEnableCheck;
    HWND hDeleteBtn;
    HWND hHourEdit;
    HWND hHourUd;
    HWND hMinEdit;
    HWND hMinUd;
    HWND hBriEdit;
    HWND hBriUd;
    HWND hTargetCombo;
    HWND hEffectCombo;
    char extra_target_id[128];
    int target_count;
    int effect_actions[MAX_SCHED_FX_ITEMS];
    char effect_names[MAX_SCHED_FX_ITEMS][64];
    int effect_count;
} SchedCardCtrls;

typedef struct {
    RECT card_rect;
    bool shaded;
} PaintedCardRect;

static const wchar_t * const g_tabTitles[NUM_SETTINGS_TABS] = {
    L"General",
    L"Color Effects",
    L"Pause List",
    L"Displays",
    L"Schedules",
    L"Solar",
    L"Icon",
    L"Updates"
};

static HINSTANCE g_hInstance = NULL;
static HWND g_hDaemonWnd = NULL;
static AppSettings *g_settings = NULL;

static HWND g_hSettingsWnd = NULL;
static HWND g_hPageWnd = NULL;
static UINT g_dpi = 96;
static int g_activeTab = 0;
static int g_hoveredTab = -1;
static bool g_tabTracking = false;
static int g_tabPressed = -1;

static int g_scrollY = 0;
static int g_contentHeight = 0;
static bool g_suppressEvents = false;
static bool g_dirtyThreshold = false;
static bool g_dirtyNickname = false;
static bool g_dirtyHkVal = false;
static bool g_dirtyMonSize = false;
static bool g_dirtyMonClamp = false;
static bool g_dirtyIdle = false;
static bool g_dirtySched = false;
static bool g_dirtySolar = false;
static bool g_dirtyClrTemp = false;

/* GDI resources created when settings open and freed on close */
static HFONT g_fRegular = NULL;
static HFONT g_fHeader = NULL;
static HFONT g_fBold = NULL;
static HFONT g_fSmall = NULL;
static HFONT g_fTab = NULL;
static HBRUSH g_brPage = NULL;
static HBRUSH g_brCard = NULL;
static HBRUSH g_brCardAlt = NULL;
static HBRUSH g_brTabBar = NULL;

static MonRowCtrls *g_monCtrls = NULL;
static int g_monCtrlCount = 0;
static HotkeyCardCtrls *g_cardCtrls = NULL;
static int g_cardCtrlCount = 0;
static SchedCardCtrls *g_schedCtrls = NULL;
static int g_schedCtrlCount = 0;
static PaintedCardRect *g_cardRects = NULL;
static int g_cardRectCount = 0;
static char (*g_sharedTargetIds)[128] = NULL;
static int g_sharedTargetCount = 0;
static bool g_commonCtrlsInit = false;

static void ensure_common_controls(void) {
    if (g_commonCtrlsInit) return;
    INITCOMMONCONTROLSEX icc;
    memset(&icc, 0, sizeof(icc));
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_BAR_CLASSES | ICC_STANDARD_CLASSES | ICC_UPDOWN_CLASS;
    InitCommonControlsEx(&icc);
    g_commonCtrlsInit = true;
}

static const char *get_card_target_id(const HotkeyCardCtrls *cc, int sel) {
    if (!cc || sel < 0 || sel >= cc->target_count) return "ALL";
    if (g_sharedTargetIds && sel < g_sharedTargetCount) {
        return g_sharedTargetIds[sel];
    }
    if (cc->extra_target_id[0]) {
        return cc->extra_target_id;
    }
    return "ALL";
}

static void populate_shared_targets(const KnownMonitorView *known, int knownCount) {
    if (!g_sharedTargetIds) return;
    g_sharedTargetCount = 0;
    settings_copy_str(g_sharedTargetIds[g_sharedTargetCount++], 128, "ALL");
    for (int m = 0; m < knownCount && g_sharedTargetCount < MAX_KNOWN_MONITORS + 1; m++) {
        settings_copy_str(g_sharedTargetIds[g_sharedTargetCount++], 128, known[m].hardware_id);
    }
}

static void format_monitor_target_label(const KnownMonitorView *m, wchar_t *out, size_t max_len) {
    if (!m || !out || max_len == 0) return;
    if (m->is_internal) {
        if (m->nickname[0]) {
            swprintf(out, max_len,
                     m->is_connected ? L"%ls (Built-in)" : L"%ls (Built-in, Offline)",
                     m->display_name);
        } else if (_wcsicmp(m->display_name, L"Built-in Display") == 0) {
            swprintf(out, max_len,
                     m->is_connected ? L"Built-in Display" : L"Built-in Display (Offline)");
        } else {
            swprintf(out, max_len,
                     m->is_connected ? L"Built-in: %ls" : L"Built-in (Offline): %ls",
                     m->display_name);
        }
    } else if (m->is_connected) {
        wcsncpy(out, m->display_name, max_len - 1);
        out[max_len - 1] = L'\0';
    } else {
        swprintf(out, max_len, L"%ls (Offline)", m->display_name);
    }
}

/* Cached per-tab control HWNDs for live refresh */
static HWND g_hAutoModeCheck = NULL;
static HWND g_hFullscreenCheck = NULL;
static HWND g_hShowExitCheck = NULL;
static HWND g_hStartupCheck = NULL;
static HWND g_hDisableLargeCheck = NULL;
static HWND g_hPerMonCheck = NULL;
static HWND g_hGenFilterModeCombo = NULL;
static HWND g_hGenFilterList = NULL;
static HWND g_hGenFilterEdit = NULL;
static HWND g_hGenFilterAddBtn = NULL;
static HWND g_hGenFilterRemoveBtn = NULL;
static HWND g_hGenFilterBrowseBtn = NULL;
static HWND g_hGenFilterPickBtn = NULL;
static HWND g_hClickCombo = NULL;
static HWND g_hRightClickCombo = NULL;
static HWND g_hClickEffectCombo = NULL;
static HWND g_hRightClickEffectCombo = NULL;
static HWND g_hThreshLabel = NULL;
static HWND g_hThreshDetectedLabel = NULL;
static int  g_threshStatusKind = 0; /* 0=disabled/neutral, 1=active keep shown, 2=unknown/0" */
static HWND g_hThreshSlider = NULL;
static HWND g_hDetectCombo = NULL;
static HWND g_hClrEnableCheck = NULL;
static HWND g_hClrTempCheck = NULL;
static HWND g_hClrTempSlider = NULL;
static HWND g_hClrTempLabel = NULL;
static HWND g_hClrSmoothCheck = NULL;
static HWND g_hClrSmoothMsEdit = NULL;
static HWND g_hClrPauseList = NULL;
static HWND g_hClrPauseEdit = NULL;
static HWND g_hClrThemeList = NULL;
static HWND g_hSolEnableCheck = NULL;
static HWND g_hSolLatEdit = NULL;
static HWND g_hSolLonEdit = NULL;
static HWND g_hSolDetectBtn = NULL;
static HWND g_hSolTimesLabel = NULL;
static HWND g_hSolCtrlBriCheck = NULL;
static HWND g_hSolDayBriSlider = NULL;
static HWND g_hSolDayBriLabel = NULL;
static HWND g_hSolNightBriSlider = NULL;
static HWND g_hSolNightBriLabel = NULL;
static HWND g_hSolCtrlKCheck = NULL;
static HWND g_hSolDayKSlider = NULL;
static HWND g_hSolDayKLabel = NULL;
static HWND g_hSolNightKSlider = NULL;
static HWND g_hSolNightKLabel = NULL;
static HWND g_hSolTransEdit = NULL;
static HWND g_hSolTransUd = NULL;
static volatile LONG g_solDetecting = 0;
static HWND g_hClrNewBtn = NULL;
static HWND g_hClrCloneBtn = NULL;
static HWND g_hClrDelBtn = NULL;
static HWND g_hClrMatName = NULL;
static HWND g_hClrMatSaveBtn = NULL;
static HWND g_hClrMatResetBtn = NULL;
static HWND g_hClrCells[5][5];
static int g_clrListCustomIdx = -1; /* -1 if built-in selected, else 0..custom_matrix_count-1 */
static int g_clrCachedCustomCount = -1;
static int g_briCachedRuleCount = -1;
static HWND g_hUpdCheckBtn = NULL;
static HWND g_hUpdLastLabel = NULL;
static HWND g_hUpdAutoCheck = NULL;
static HWND g_hUpdPreCheck = NULL;
static HWND g_hUpdShowNotify = NULL;
static HWND g_hUpdAutoInstall = NULL;
static HWND g_hUpdShowBadge = NULL;
static HWND g_hUpdFreqCombo = NULL;
static HWND g_hImpStatusLabel = NULL;
static HWND g_hBriLinkCheck = NULL;
static HWND g_hBriClampCombo = NULL;
static HWND g_hIdleEnableCheck = NULL;
static HWND g_hIdleTimeEdit = NULL;
static HWND g_hIdleTimeUd = NULL;
static HWND g_hIdleUnitCombo = NULL;
static HWND g_hIdleLevelSlider = NULL;
static HWND g_hIdleLevelLabel = NULL;
static HWND g_hSchedEnableCheck = NULL;
static wchar_t g_impStatusText[512] = L"Ready to export or import preferences.";
static bool g_impStatusIsError = false;

static void settings_save_locked_snapshot(void) {
    if (g_settings) {
        settings_save_locked(g_settings);
    }
}

static void create_ui_fonts(UINT dpi) {
    if (g_fRegular) DeleteObject(g_fRegular);
    if (g_fHeader) DeleteObject(g_fHeader);
    if (g_fBold) DeleteObject(g_fBold);
    if (g_fSmall) DeleteObject(g_fSmall);
    if (g_fTab) DeleteObject(g_fTab);

    g_fRegular = CreateFontW(-MulDiv(10, (int)dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                             DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    g_fBold = CreateFontW(-MulDiv(10, (int)dpi, 72), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                          DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                          DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    g_fHeader = CreateFontW(-MulDiv(12, (int)dpi, 72), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                            DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    g_fSmall = CreateFontW(-MulDiv(9, (int)dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                           DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    g_fTab = CreateFontW(-MulDiv(10, (int)dpi, 72), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                         DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                         DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
}

static void free_ui_resources(void) {
    if (g_fRegular) { DeleteObject(g_fRegular); g_fRegular = NULL; }
    if (g_fHeader)  { DeleteObject(g_fHeader);  g_fHeader = NULL; }
    if (g_fBold)    { DeleteObject(g_fBold);    g_fBold = NULL; }
    if (g_fSmall)   { DeleteObject(g_fSmall);   g_fSmall = NULL; }
    if (g_fTab)     { DeleteObject(g_fTab);     g_fTab = NULL; }
    if (g_brPage)   { DeleteObject(g_brPage);   g_brPage = NULL; }
    if (g_brCard)    { DeleteObject(g_brCard);    g_brCard = NULL; }
    if (g_brCardAlt) { DeleteObject(g_brCardAlt); g_brCardAlt = NULL; }
    if (g_brTabBar) { DeleteObject(g_brTabBar); g_brTabBar = NULL; }
}

/* ================= HotkeyInputBox Custom Control ================= */

#define HKBOX_MAX_DOWN 8

typedef struct {
    char accel[128];
    char prev_accel[128];
    char down_keys[HKBOX_MAX_DOWN][24];
    int down_count;
    bool is_recording;
    bool has_captured;
    UINT ctrl_id;
} HotkeyBoxData;

static bool is_modifier_token(const char *k) {
    return _stricmp(k, "Ctrl") == 0 || _stricmp(k, "Control") == 0 ||
           _stricmp(k, "Alt") == 0 || _stricmp(k, "Shift") == 0 ||
           _stricmp(k, "Super") == 0 || _stricmp(k, "Win") == 0 ||
           _stricmp(k, "CommandOrControl") == 0;
}

static bool accel_scan_tokens(const char *accel, bool *out_has_mod, bool *out_has_prim) {
    bool has_mod = false;
    bool has_prim = false;
    if (accel && *accel) {
        const char *p = accel;
        while (*p) {
            while (*p == ' ' || *p == '\t') p++;
            if (!*p) break;
            char tok[64];
            size_t tlen = 0;
            if (*p == '+') {
                tok[tlen++] = '+';
                p++;
                while (*p == ' ' || *p == '\t') p++;
                if (*p == '+') p++;
            } else {
                while (*p && *p != '+') {
                    if (tlen + 1 < sizeof(tok)) tok[tlen++] = *p;
                    p++;
                }
                while (tlen > 0 && (tok[tlen - 1] == ' ' || tok[tlen - 1] == '\t')) tlen--;
                if (*p == '+') p++;
            }
            tok[tlen] = '\0';
            if (tok[0]) {
                if (is_modifier_token(tok)) has_mod = true;
                else has_prim = true;
            }
        }
    }
    if (out_has_mod) *out_has_mod = has_mod;
    if (out_has_prim) *out_has_prim = has_prim;
    return has_prim;
}

static bool accel_has_primary(const char *accel) {
    return accel_scan_tokens(accel, NULL, NULL);
}

static bool accel_is_complete(const char *accel) {
    bool hm = false, hp = false;
    accel_scan_tokens(accel, &hm, &hp);
    return hm && hp;
}

static void hkbox_build_accel(HotkeyBoxData *d) {
    bool has_ctrl = false, has_alt = false, has_shift = false, has_super = false;
    char primaries[96] = "";

    for (int i = 0; i < d->down_count; i++) {
        const char *k = d->down_keys[i];
        if (strcmp(k, "Ctrl") == 0) has_ctrl = true;
        else if (strcmp(k, "Alt") == 0) has_alt = true;
        else if (strcmp(k, "Shift") == 0) has_shift = true;
        else if (strcmp(k, "Super") == 0) has_super = true;
        else {
            if (primaries[0]) strncat(primaries, "+", sizeof(primaries) - strlen(primaries) - 1);
            strncat(primaries, k, sizeof(primaries) - strlen(primaries) - 1);
        }
    }

    snprintf(d->accel, sizeof(d->accel), "%s%s%s%s%.95s",
             has_ctrl ? "Ctrl+" : "",
             has_alt ? "Alt+" : "",
             has_shift ? "Shift+" : "",
             has_super ? "Super+" : "",
             primaries);

    /* Remove trailing '+' only when there is no primary and user released keys; keep while holding */
    size_t len = strlen(d->accel);
    if (len > 0 && d->accel[len - 1] == '+') {
        d->accel[len - 1] = '\0';
    }
}

static void hkbox_notify_parent(HWND hwnd, HotkeyBoxData *d) {
    HWND hParent = GetParent(hwnd);
    if (hParent) {
        SendMessageW(hParent, WM_COMMAND, MAKEWPARAM(d->ctrl_id, HN_CHANGED), (LPARAM)hwnd);
    }
}

static void hkbox_remove_key(HotkeyBoxData *d, const char *name) {
    for (int i = 0; i < d->down_count; i++) {
        if (strcmp(d->down_keys[i], name) == 0) {
            memmove(&d->down_keys[i], &d->down_keys[i + 1],
                    sizeof(d->down_keys[0]) * (size_t)(d->down_count - i - 1));
            d->down_count--;
            i--;
        }
    }
}

static void hkbox_prune_released(HotkeyBoxData *d) {
    if ((GetAsyncKeyState(VK_CONTROL) & 0x8000) == 0) hkbox_remove_key(d, "Ctrl");
    if ((GetAsyncKeyState(VK_MENU) & 0x8000) == 0)    hkbox_remove_key(d, "Alt");
    if ((GetAsyncKeyState(VK_SHIFT) & 0x8000) == 0)   hkbox_remove_key(d, "Shift");
    if (((GetAsyncKeyState(VK_LWIN) & 0x8000) == 0) &&
        ((GetAsyncKeyState(VK_RWIN) & 0x8000) == 0))  hkbox_remove_key(d, "Super");
}

static LRESULT CALLBACK HotkeyBoxWndProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam) {
    HotkeyBoxData *d = (HotkeyBoxData *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);

    switch (uMsg) {
        case WM_CREATE: {
            CREATESTRUCTW *cs = (CREATESTRUCTW *)lParam;
            d = (HotkeyBoxData *)calloc(1, sizeof(HotkeyBoxData));
            if (d) {
                d->ctrl_id = (UINT)(UINT_PTR)cs->hMenu;
                SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)d);
            }
            return 0;
        }

        case WM_DESTROY:
            if (d) {
                if (d->is_recording) {
                    d->is_recording = false;
                    hotkeys_suspend(false);
                }
                free(d);
                SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            }
            return 0;

        case WM_GETDLGCODE:
            return DLGC_WANTALLKEYS | DLGC_WANTARROWS | DLGC_WANTTAB;

        case WM_LBUTTONDOWN:
            SetFocus(hwnd);
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;

        case WM_SETFOCUS:
            if (d) {
                settings_copy_str(d->prev_accel, sizeof(d->prev_accel), d->accel);
                d->is_recording = true;
                d->down_count = 0;
                d->has_captured = false;
                hotkeys_suspend(true);
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;

        case WM_KILLFOCUS:
            if (d) {
                bool was_rec = d->is_recording;
                bool captured = d->has_captured;
                d->is_recording = false;
                d->down_count = 0;
                d->has_captured = false;
                if (was_rec) {
                    bool commit = (captured && accel_is_complete(d->accel));
                    if (!commit) {
                        settings_copy_str(d->accel, sizeof(d->accel), d->prev_accel);
                    }
                    hotkeys_suspend(false);
                    if (commit) {
                        hkbox_notify_parent(hwnd, d);
                    }
                }
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;

        case WM_CHAR:
        case WM_SYSCHAR:
            return 0;

        case WM_KEYDOWN:
        case WM_SYSKEYDOWN: {
            if (!d || !d->is_recording) break;
            UINT vk = (UINT)wParam;
            if ((lParam & (1LL << 30)) != 0) return 0; /* Ignore auto-repeat */

            if ((vk == VK_BACK || vk == VK_DELETE) && d->down_count == 0) {
                d->accel[0] = '\0';
                d->is_recording = false;
                d->has_captured = false;
                hotkeys_suspend(false); /* Resume BEFORE notifying parent so hotkeys_reload() runs */
                hkbox_notify_parent(hwnd, d);
                InvalidateRect(hwnd, NULL, FALSE);
                SetFocus(GetParent(hwnd));
                return 0;
            }
            if (vk == VK_ESCAPE && d->down_count == 0) {
                settings_copy_str(d->accel, sizeof(d->accel), d->prev_accel);
                d->is_recording = false;
                d->has_captured = false;
                hotkeys_suspend(false);
                InvalidateRect(hwnd, NULL, FALSE);
                SetFocus(GetParent(hwnd));
                return 0;
            }

            char key_name[24];
            if (!hotkeys_vk_to_name(vk, key_name, sizeof(key_name))) return 0;

            bool is_mod = is_modifier_token(key_name);
            /* Require at least one held modifier before accepting a primary key */
            if (!is_mod) {
                bool has_mod_down = false;
                for (int i = 0; i < d->down_count; i++) {
                    if (is_modifier_token(d->down_keys[i])) {
                        has_mod_down = true;
                        break;
                    }
                }
                if (!has_mod_down) {
                    return 0;
                }
            }

            if (!d->has_captured) {
                d->accel[0] = '\0';
                d->has_captured = true;
            }

            /* Allow at most one non-modifier primary key in the current capture */
            if (!is_mod && accel_has_primary(d->accel)) {
                return 0;
            }

            bool exists = false;
            for (int i = 0; i < d->down_count; i++) {
                if (strcmp(d->down_keys[i], key_name) == 0) {
                    exists = true;
                    break;
                }
            }
            if (!exists && d->down_count < HKBOX_MAX_DOWN) {
                settings_copy_str(d->down_keys[d->down_count], sizeof(d->down_keys[0]), key_name);
                d->down_count++;
                hkbox_build_accel(d);
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        }

        case WM_KEYUP:
        case WM_SYSKEYUP: {
            if (!d) break;
            UINT vk = (UINT)wParam;
            char key_name[24];
            bool is_mod_up = false;
            if (hotkeys_vk_to_name(vk, key_name, sizeof(key_name))) {
                is_mod_up = is_modifier_token(key_name);
                hkbox_remove_key(d, key_name);
            }
            /* Handle VK mismatch on keyup (e.g. Shift+Numpad changing VK_UP -> VK_NUMPAD8) */
            if (!is_mod_up) {
                for (int i = d->down_count - 1; i >= 0; i--) {
                    if (!is_modifier_token(d->down_keys[i])) {
                        hkbox_remove_key(d, d->down_keys[i]);
                    }
                }
            }
            hkbox_prune_released(d);

            if (d->down_count == 0 && d->is_recording && d->has_captured) {
                bool commit = accel_is_complete(d->accel);
                d->is_recording = false;
                d->has_captured = false;
                if (!commit) {
                    settings_copy_str(d->accel, sizeof(d->accel), d->prev_accel);
                }
                hotkeys_suspend(false);
                if (commit) {
                    hkbox_notify_parent(hwnd, d);
                }
                InvalidateRect(hwnd, NULL, FALSE);
                SetFocus(GetParent(hwnd));
            }
            return 0;
        }

        case WM_SETTEXT: {
            if (d && lParam) {
                const wchar_t *wtxt = (const wchar_t *)lParam;
                wide_to_utf8(wtxt, d->accel, sizeof(d->accel));
                settings_copy_str(d->prev_accel, sizeof(d->prev_accel), d->accel);
                d->has_captured = false;
                InvalidateRect(hwnd, NULL, FALSE);
                return TRUE;
            }
            return FALSE;
        }

        case WM_GETTEXTLENGTH: {
            if (d) {
                wchar_t tmp[128];
                utf8_to_wide(d->accel, tmp, sizeof(tmp) / sizeof(tmp[0]));
                return (LRESULT)wcslen(tmp);
            }
            return 0;
        }

        case WM_GETTEXT: {
            if (d && lParam && wParam > 0) {
                wchar_t *out = (wchar_t *)lParam;
                utf8_to_wide(d->accel, out, (size_t)wParam);
                return (LRESULT)wcslen(out);
            }
            return 0;
        }

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc;
            GetClientRect(hwnd, &rc);

            bool focused = (GetFocus() == hwnd);
            COLORREF fillCol = focused ? RGB(240, 248, 255) : RGB(255, 255, 255);
            COLORREF borderCol = focused ? RGB(0, 120, 215) : RGB(180, 185, 195);

            HBRUSH hBr = CreateSolidBrush(fillCol);
            FillRect(hdc, &rc, hBr);
            DeleteObject(hBr);

            HPEN hPen = CreatePen(PS_SOLID, focused ? 2 : 1, borderCol);
            HPEN oldP = (HPEN)SelectObject(hdc, hPen);
            HBRUSH oldB = (HBRUSH)SelectObject(hdc, GetStockObject(NULL_BRUSH));
            Rectangle(hdc, rc.left, rc.top, rc.right, rc.bottom);
            SelectObject(hdc, oldB);
            SelectObject(hdc, oldP);
            DeleteObject(hPen);

            SetBkMode(hdc, TRANSPARENT);
            HFONT oldF = g_fRegular ? (HFONT)SelectObject(hdc, g_fRegular) : NULL;

            wchar_t disp[128];
            if (!d || !d->accel[0]) {
                wcscpy(disp, L"Press shortcut...");
                SetTextColor(hdc, RGB(130, 135, 145));
            } else {
                utf8_to_wide(d->accel, disp, 128);
                SetTextColor(hdc, accel_is_complete(d->accel) ? RGB(20, 20, 20) : RGB(40, 80, 160));
            }
            DrawTextW(hdc, disp, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            if (oldF) SelectObject(hdc, oldF);

            EndPaint(hwnd, &ps);
            return 0;
        }
    }

    return DefWindowProcW(hwnd, uMsg, wParam, lParam);
}

/* ================= Layout & Page Construction ================= */

static HWND make_label(HWND parent, const wchar_t *text, int x, int y, int w, int h, HFONT font, UINT id, DWORD extra_style) {
    HWND hw = CreateWindowExW(0, L"STATIC", text,
                              WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX | extra_style,
                              x, y, w, h, parent, (HMENU)(UINT_PTR)id, g_hInstance, NULL);
    if (hw && font) SendMessageW(hw, WM_SETFONT, (WPARAM)font, FALSE);
    return hw;
}

static HWND make_checkbox(HWND parent, const wchar_t *text, int x, int y, int w, int h, UINT id, bool checked) {
    HWND hw = CreateWindowExW(0, L"BUTTON", text,
                              WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                              x, y, w, h, parent, (HMENU)(UINT_PTR)id, g_hInstance, NULL);
    if (hw) {
        if (g_fRegular) SendMessageW(hw, WM_SETFONT, (WPARAM)g_fRegular, FALSE);
        SendMessageW(hw, BM_SETCHECK, checked ? BST_CHECKED : BST_UNCHECKED, 0);
    }
    return hw;
}

static HWND make_combo(HWND parent, int x, int y, int w, int h, UINT id, HFONT font, DWORD extra_style) {
    HWND hw = CreateWindowExW(0, L"COMBOBOX", L"",
                              WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | extra_style,
                              x, y, w, h, parent, (HMENU)(UINT_PTR)id, g_hInstance, NULL);
    if (hw) {
        if (font) SendMessageW(hw, WM_SETFONT, (WPARAM)font, FALSE);
        ui_disable_wheel_scroll(hw, true);
    }
    return hw;
}

static void flush_pending_threshold(void);
static void save_pending_monitor_sizes(bool normalize_ui);
static void save_pending_monitor_clamps(bool normalize_ui);
static void save_pending_nicknames_and_sync_combos(void);
static void save_pending_idle_settings(bool normalize_ui);
static void save_pending_schedule_edits(bool normalize_ui);
static void save_pending_solar_settings(bool normalize_ui);

static void flush_dirty_page_edits(void) {
    if (g_dirtyThreshold) {
        g_dirtyThreshold = false;
        if (g_hPageWnd) KillTimer(g_hPageWnd, IDT_THRESHOLD_SAVE);
        if (g_hThreshSlider && IsWindow(g_hThreshSlider)) {
            flush_pending_threshold();
        }
    }
    if (g_dirtyNickname) {
        g_dirtyNickname = false;
        if (g_hPageWnd) KillTimer(g_hPageWnd, IDT_NICKNAME_SAVE);
        bool has_ctrl = false;
        for (int i = 0; i < g_monCtrlCount; i++) {
            if (g_monCtrls[i].hNickEdit && IsWindow(g_monCtrls[i].hNickEdit)) {
                has_ctrl = true;
                break;
            }
        }
        if (has_ctrl) {
            save_pending_nicknames_and_sync_combos();
        }
    }
    if (g_dirtyMonSize) {
        g_dirtyMonSize = false;
        if (g_hPageWnd) KillTimer(g_hPageWnd, IDT_MON_SIZE_SAVE);
        bool has_ctrl = false;
        for (int i = 0; i < g_monCtrlCount; i++) {
            if (g_monCtrls[i].hSizeEdit && IsWindow(g_monCtrls[i].hSizeEdit)) {
                has_ctrl = true;
                break;
            }
        }
        if (has_ctrl) {
            save_pending_monitor_sizes(true);
        }
    }
    if (g_dirtyMonClamp) {
        g_dirtyMonClamp = false;
        if (g_hPageWnd) KillTimer(g_hPageWnd, IDT_MON_CLAMP_SAVE);
        bool has_ctrl = false;
        for (int i = 0; i < g_monCtrlCount; i++) {
            if (g_monCtrls[i].hMinEdit && IsWindow(g_monCtrls[i].hMinEdit)) {
                has_ctrl = true;
                break;
            }
        }
        if (has_ctrl) {
            save_pending_monitor_clamps(true);
        }
    }
    if (g_dirtyHkVal) {
        g_dirtyHkVal = false;
        if (g_hPageWnd) KillTimer(g_hPageWnd, IDT_HK_VAL_SAVE);
        bool has_ctrl = false;
        for (int i = 0; i < g_cardCtrlCount; i++) {
            if ((g_cardCtrls[i].hValEdit && IsWindow(g_cardCtrls[i].hValEdit)) ||
                (g_cardCtrls[i].hInputCustomEdit && IsWindow(g_cardCtrls[i].hInputCustomEdit))) {
                has_ctrl = true;
                break;
            }
        }
        if (has_ctrl && g_settings) {
            settings_save_locked_snapshot();
            hotkeys_reload();
        }
    }
    if (g_dirtyIdle) {
        g_dirtyIdle = false;
        if (g_hPageWnd) KillTimer(g_hPageWnd, IDT_IDLE_SAVE);
        if (g_hIdleTimeEdit && IsWindow(g_hIdleTimeEdit)) {
            save_pending_idle_settings(true);
        }
    }
    if (g_dirtySched) {
        g_dirtySched = false;
        if (g_hPageWnd) KillTimer(g_hPageWnd, IDT_SCHED_SAVE);
        if (g_schedCtrls && g_schedCtrlCount > 0) {
            save_pending_schedule_edits(true);
        }
    }
    if (g_dirtySolar) {
        g_dirtySolar = false;
        if (g_hPageWnd) KillTimer(g_hPageWnd, IDT_SOLAR_SAVE);
        if (g_hSolLatEdit && IsWindow(g_hSolLatEdit)) {
            save_pending_solar_settings(true);
        }
    }
    if (g_dirtyClrTemp) {
        g_dirtyClrTemp = false;
        if (g_hPageWnd) KillTimer(g_hPageWnd, IDT_CLR_TEMP_SAVE);
        if (g_settings) {
            settings_save_locked_snapshot();
            if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_APPLY_COLOR_EFFECT, 0, 0);
        }
    }
}

static void destroy_all_page_children(void) {
    g_dirtyThreshold = false;
    g_dirtyNickname = false;
    g_dirtyMonSize = false;
    g_dirtyMonClamp = false;
    g_dirtyHkVal = false;
    g_dirtyIdle = false;
    g_dirtySched = false;
    g_dirtySolar = false;
    g_dirtyClrTemp = false;

    if (g_hPageWnd) {
        KillTimer(g_hPageWnd, IDT_THRESHOLD_SAVE);
        KillTimer(g_hPageWnd, IDT_NICKNAME_SAVE);
        KillTimer(g_hPageWnd, IDT_HK_VAL_SAVE);
        KillTimer(g_hPageWnd, IDT_MON_SIZE_SAVE);
        KillTimer(g_hPageWnd, IDT_MON_CLAMP_SAVE);
        KillTimer(g_hPageWnd, IDT_IDLE_SAVE);
        KillTimer(g_hPageWnd, IDT_SCHED_SAVE);
        KillTimer(g_hPageWnd, IDT_SOLAR_SAVE);
        KillTimer(g_hPageWnd, IDT_CLR_TEMP_SAVE);
    }

    bool prevSuppress = g_suppressEvents;
    g_suppressEvents = true;
    HWND child = NULL;
    HWND prev = NULL;
    while ((child = GetWindow(g_hPageWnd, GW_CHILD)) != NULL && child != prev) {
        prev = child;
        DestroyWindow(child);
    }
    g_suppressEvents = prevSuppress;

    g_monCtrlCount = 0;
    g_cardCtrlCount = 0;
    g_cardRectCount = 0;
    free(g_schedCtrls);
    g_schedCtrls = NULL;
    g_schedCtrlCount = 0;

    g_hAutoModeCheck = NULL;
    g_hFullscreenCheck = NULL;
    g_hShowExitCheck = NULL;
    g_hStartupCheck = NULL;
    g_hDisableLargeCheck = NULL;
    g_hPerMonCheck = NULL;
    g_hGenFilterModeCombo = NULL;
    g_hGenFilterList = NULL;
    g_hGenFilterEdit = NULL;
    g_hGenFilterAddBtn = NULL;
    g_hGenFilterRemoveBtn = NULL;
    g_hGenFilterBrowseBtn = NULL;
    g_hGenFilterPickBtn = NULL;
    g_hClickCombo = NULL;
    g_hRightClickCombo = NULL;
    g_hClickEffectCombo = NULL;
    g_hRightClickEffectCombo = NULL;
    g_hThreshLabel = NULL;
    g_hThreshDetectedLabel = NULL;
    g_threshStatusKind = 0;
    g_hThreshSlider = NULL;
    g_hDetectCombo = NULL;
    g_hClrEnableCheck = NULL;
    g_hClrTempCheck = NULL;
    g_hClrTempSlider = NULL;
    g_hClrTempLabel = NULL;
    g_hClrSmoothCheck = NULL;
    g_hClrSmoothMsEdit = NULL;
    g_hClrPauseList = NULL;
    g_hClrPauseEdit = NULL;
    g_hClrThemeList = NULL;
    g_hSolEnableCheck = NULL;
    g_hSolLatEdit = NULL;
    g_hSolLonEdit = NULL;
    g_hSolDetectBtn = NULL;
    g_hSolTimesLabel = NULL;
    g_hSolCtrlBriCheck = NULL;
    g_hSolDayBriSlider = NULL;
    g_hSolDayBriLabel = NULL;
    g_hSolNightBriSlider = NULL;
    g_hSolNightBriLabel = NULL;
    g_hSolCtrlKCheck = NULL;
    g_hSolDayKSlider = NULL;
    g_hSolDayKLabel = NULL;
    g_hSolNightKSlider = NULL;
    g_hSolNightKLabel = NULL;
    g_hSolTransEdit = NULL;
    g_hSolTransUd = NULL;
    g_hClrNewBtn = NULL;
    g_hClrCloneBtn = NULL;
    g_hClrDelBtn = NULL;
    g_hClrMatName = NULL;
    g_hClrMatSaveBtn = NULL;
    g_hClrMatResetBtn = NULL;
    memset(g_hClrCells, 0, sizeof(g_hClrCells));
    g_hUpdCheckBtn = NULL;
    g_hUpdLastLabel = NULL;
    g_hUpdAutoCheck = NULL;
    g_hUpdPreCheck = NULL;
    g_hUpdShowNotify = NULL;
    g_hUpdAutoInstall = NULL;
    g_hUpdShowBadge = NULL;
    g_hUpdFreqCombo = NULL;
    g_hImpStatusLabel = NULL;
    g_hBriLinkCheck = NULL;
    g_hBriClampCombo = NULL;
    g_hIdleEnableCheck = NULL;
    g_hIdleTimeEdit = NULL;
    g_hIdleTimeUd = NULL;
    g_hIdleUnitCombo = NULL;
    g_hIdleLevelSlider = NULL;
    g_hIdleLevelLabel = NULL;
    g_hSchedEnableCheck = NULL;
}

static int find_rule_index_by_id(const char *rule_id) {
    if (!g_settings || !rule_id || !*rule_id) return -1;
    for (int i = 0; i < g_settings->shortcut_count; i++) {
        if (strcmp(g_settings->shortcuts[i].id, rule_id) == 0) return i;
    }
    return -1;
}

static void update_scrollbar(void) {
    if (!g_hPageWnd) return;
    RECT rc;
    GetClientRect(g_hPageWnd, &rc);
    int pageH = rc.bottom - rc.top;
    if (pageH < 1) pageH = 1;

    int oldScroll = g_scrollY;
    int maxScroll = g_contentHeight - pageH;
    if (maxScroll < 0) maxScroll = 0;
    if (g_scrollY > maxScroll) g_scrollY = maxScroll;
    if (g_scrollY < 0) g_scrollY = 0;

    if (g_scrollY != oldScroll) {
        int delta = oldScroll - g_scrollY;
        for (int i = 0; i < g_cardRectCount; i++) {
            OffsetRect(&g_cardRects[i].card_rect, 0, delta);
        }
        ScrollWindowEx(g_hPageWnd, 0, delta, NULL, NULL, NULL, NULL, SW_SCROLLCHILDREN | SW_INVALIDATE | SW_ERASE);
    }

    SCROLLINFO si;
    memset(&si, 0, sizeof(si));
    si.cbSize = sizeof(si);
    si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    si.nMin = 0;
    si.nMax = (g_contentHeight > pageH) ? (g_contentHeight - 1) : 0;
    si.nPage = (UINT)pageH;
    si.nPos = g_scrollY;
    SetScrollInfo(g_hPageWnd, SB_VERT, &si, TRUE);
}

static void scroll_page_to(int newY) {
    RECT rc;
    GetClientRect(g_hPageWnd, &rc);
    int pageH = rc.bottom - rc.top;
    int maxScroll = g_contentHeight - pageH;
    if (maxScroll < 0) maxScroll = 0;
    if (newY < 0) newY = 0;
    if (newY > maxScroll) newY = maxScroll;

    int delta = g_scrollY - newY;
    if (delta == 0) return;

    g_scrollY = newY;
    for (int i = 0; i < g_cardRectCount; i++) {
        OffsetRect(&g_cardRects[i].card_rect, 0, delta);
    }
    ScrollWindowEx(g_hPageWnd, 0, delta, NULL, NULL, NULL, NULL, SW_SCROLLCHILDREN | SW_INVALIDATE | SW_ERASE);

    SCROLLINFO si;
    memset(&si, 0, sizeof(si));
    si.cbSize = sizeof(si);
    si.fMask = SIF_POS;
    si.nPos = g_scrollY;
    SetScrollInfo(g_hPageWnd, SB_VERT, &si, TRUE);
}

static void update_card_status_label(const HotkeyCardCtrls *card) {
    if (!card || !card->hStatusLabel || !g_settings) return;

    settings_lock();
    bool valid_idx = (card->rule_index >= 0 && card->rule_index < g_settings->shortcut_count);
    BrightnessShortcutRule r;
    if (valid_idx) {
        r = g_settings->shortcuts[card->rule_index];
    }
    settings_unlock();
    if (!valid_idx) return;

    const wchar_t *txt = L"Ready";
    if (!r.enabled) {
        txt = L"Disabled";
    } else if (!r.accelerator[0] && (!r.key[0] || _stricmp(r.key, "None") == 0)) {
        txt = L"Not set";
    } else if (!r.is_valid) {
        txt = L"Invalid Shortcut";
    } else if (r.is_registered) {
        txt = L"Active";
    } else {
        txt = L"In Use / Failed";
    }
    SetWindowTextW(card->hStatusLabel, txt);
}

static void sync_large_screen_ui_controls(bool disable_override, int thresh_val, LargeScreenDetectionMode det_mode) {
    bool enabled = !disable_override;
    if (g_hThreshLabel && IsWindow(g_hThreshLabel)) {
        EnableWindow(g_hThreshLabel, enabled ? TRUE : FALSE);
        InvalidateRect(g_hThreshLabel, NULL, TRUE);
    }
    if (g_hThreshSlider && IsWindow(g_hThreshSlider)) {
        EnableWindow(g_hThreshSlider, enabled ? TRUE : FALSE);
        InvalidateRect(g_hThreshSlider, NULL, TRUE);
    }
    if (g_hDetectCombo && IsWindow(g_hDetectCombo)) {
        EnableWindow(g_hDetectCombo, enabled ? TRUE : FALSE);
    }
    if (g_hThreshDetectedLabel && IsWindow(g_hThreshDetectedLabel)) {
        double diag = taskbar_engine_get_detected_diagonal_inches(det_mode);
        wchar_t buf[160];
        if (!enabled) {
            g_threshStatusKind = 0;
            if (diag > 0.0) {
                swprintf(buf, 160, L"Detected: %.1f\" (Override disabled)", diag);
            } else {
                swprintf(buf, 160, L"Detected: Unavailable (Override disabled)");
            }
        } else if (diag <= 0.0) {
            g_threshStatusKind = 2;
            swprintf(buf, 160, L"Detected: Unknown (0.0\" \x2022 size unavailable)");
        } else if (diag > (double)thresh_val) {
            g_threshStatusKind = 1;
            swprintf(buf, 160, L"Detected: %.1f\" (Above %d\" \x2022 taskbar stays visible)", diag, thresh_val);
        } else {
            g_threshStatusKind = 0;
            swprintf(buf, 160, L"Detected: %.1f\" (At or below %d\" \x2022 auto-hide active)", diag, thresh_val);
        }
        SetWindowTextW(g_hThreshDetectedLabel, buf);
        InvalidateRect(g_hThreshDetectedLabel, NULL, TRUE);
    }
}

typedef struct {
    TrayClickAction action;
    const wchar_t *label;
} ClickActionItem;

static const ClickActionItem g_clickActionItems[] = {
    { CLICK_ACTION_OPEN_MENU,        L"Open Menu" },
    { CLICK_ACTION_TOGGLE_INVERSION, L"Toggle Color Effects" },
    { CLICK_ACTION_TOGGLE_AUTO_MODE, L"Toggle Auto-Hide Mode" },
    { CLICK_ACTION_SET_SHOW_MODE,    L"Show Taskbar (Always Visible)" },
    { CLICK_ACTION_SET_HIDE_MODE,    L"Hide Taskbar (Always Hidden)" },
    { CLICK_ACTION_NONE,             L"None" },
};

static void select_click_combo(HWND hCombo, TrayClickAction action) {
    if (!hCombo) return;
    int sel = 0;
    for (int i = 0; i < (int)(sizeof(g_clickActionItems) / sizeof(g_clickActionItems[0])); i++) {
        if (g_clickActionItems[i].action == action) {
            sel = i;
            break;
        }
    }
    SendMessageW(hCombo, CB_SETCURSEL, (WPARAM)sel, 0);
}

static void populate_click_combo(HWND hCombo, TrayClickAction selected) {
    if (!hCombo) return;
    for (int i = 0; i < (int)(sizeof(g_clickActionItems) / sizeof(g_clickActionItems[0])); i++) {
        SendMessageW(hCombo, CB_ADDSTRING, 0, (LPARAM)g_clickActionItems[i].label);
    }
    select_click_combo(hCombo, selected);
}

static TrayClickAction get_click_combo_action(HWND hCombo, TrayClickAction fallback) {
    if (!hCombo) return fallback;
    int sel = (int)SendMessageW(hCombo, CB_GETCURSEL, 0, 0);
    int n = (int)(sizeof(g_clickActionItems) / sizeof(g_clickActionItems[0]));
    if (sel >= 0 && sel < n) return g_clickActionItems[sel].action;
    return fallback;
}

static void populate_icon_click_combo(HWND hCombo, int selected) {
    if (!hCombo) return;
    SendMessageW(hCombo, CB_ADDSTRING, 0, (LPARAM)L"Use Global Setting");
    int sel = 0;
    int n = (int)(sizeof(g_clickActionItems) / sizeof(g_clickActionItems[0]));
    for (int i = 0; i < n; i++) {
        SendMessageW(hCombo, CB_ADDSTRING, 0, (LPARAM)g_clickActionItems[i].label);
        if ((int)g_clickActionItems[i].action == selected) {
            sel = i + 1;
        }
    }
    SendMessageW(hCombo, CB_SETCURSEL, (WPARAM)sel, 0);
}

static int get_icon_click_combo_action(HWND hCombo) {
    if (!hCombo) return TRAY_CLICK_USE_GLOBAL;
    int sel = (int)SendMessageW(hCombo, CB_GETCURSEL, 0, 0);
    int n = (int)(sizeof(g_clickActionItems) / sizeof(g_clickActionItems[0]));
    if (sel >= 1 && sel <= n) return (int)g_clickActionItems[sel - 1].action;
    return TRAY_CLICK_USE_GLOBAL;
}

static void populate_color_effect_combo(HWND hCombo, const AppSettings *ps, const char *selected) {
    if (!hCombo || !ps) return;
    SendMessageW(hCombo, CB_RESETCONTENT, 0, 0);
    SendMessageW(hCombo, CB_ADDSTRING, 0, (LPARAM)L"Last Activated");
    int sel = 0;
    int builtinCount = mag_get_builtin_count();
    for (int i = 0; i < builtinCount; i++) {
        const char *bname = mag_get_builtin_name(i);
        wchar_t tw[64];
        utf8_to_wide(bname, tw, 64);
        SendMessageW(hCombo, CB_ADDSTRING, 0, (LPARAM)tw);
        if (selected && selected[0] && _stricmp(selected, bname) == 0) {
            sel = i + 1;
        }
    }
    for (int i = 0; i < ps->custom_matrix_count && i < MAX_CUSTOM_MATRICES; i++) {
        wchar_t cw[64], itemW[96];
        utf8_to_wide(ps->custom_matrices[i].name, cw, 64);
        swprintf(itemW, 96, L"[Custom] %ls", cw);
        SendMessageW(hCombo, CB_ADDSTRING, 0, (LPARAM)itemW);
        if (selected && selected[0] && _stricmp(selected, ps->custom_matrices[i].name) == 0) {
            sel = builtinCount + i + 1;
        }
    }
    SendMessageW(hCombo, CB_SETCURSEL, (WPARAM)sel, 0);
}

static void get_color_effect_combo_value(HWND hCombo, const AppSettings *ps, char *out, size_t out_len) {
    if (!out || out_len == 0) return;
    out[0] = '\0';
    if (!hCombo || !ps) return;
    int sel = (int)SendMessageW(hCombo, CB_GETCURSEL, 0, 0);
    if (sel <= 0) return;
    int idx = sel - 1;
    int builtinCount = mag_get_builtin_count();
    if (idx < builtinCount) {
        settings_copy_str(out, out_len, mag_get_builtin_name(idx));
    } else if (idx - builtinCount < ps->custom_matrix_count && idx - builtinCount < MAX_CUSTOM_MATRICES) {
        settings_copy_str(out, out_len, ps->custom_matrices[idx - builtinCount].name);
    }
}

static void build_general_page(int pageW) {
    int padX = ui_dip(24, g_dpi);
    int y = ui_dip(18, g_dpi) - g_scrollY;
    int colW = pageW - padX * 2;
    if (colW < ui_dip(300, g_dpi)) colW = ui_dip(300, g_dpi);

    AppSettings *ps = (AppSettings *)malloc(sizeof(AppSettings));
    if (!ps) return;
    settings_lock();
    *ps = *g_settings;
    settings_unlock();

    make_label(g_hPageWnd, L"Application Behavior", padX, y, colW, ui_dip(26, g_dpi), g_fHeader, 0, 0);
    y += ui_dip(32, g_dpi);

    g_hAutoModeCheck = make_checkbox(g_hPageWnd, L"Enable Smart Auto-Hide",
                                     padX, y, colW, ui_dip(24, g_dpi), IDC_GEN_AUTO_MODE,
                                     ps->auto_mode == AUTO_MODE_AUTO);
    y += ui_dip(28, g_dpi);

    g_hPerMonCheck = make_checkbox(g_hPageWnd, L"Per-monitor taskbar auto-hide (hide only on monitors with intersecting windows)",
                                   padX + ui_dip(18, g_dpi), y, colW - ui_dip(18, g_dpi), ui_dip(24, g_dpi), IDC_GEN_PER_MON,
                                   ps->per_monitor_autohide);
    y += ui_dip(28, g_dpi);

    g_hFullscreenCheck = make_checkbox(g_hPageWnd, L"Hide taskbar when fullscreen",
                                       padX, y, colW, ui_dip(24, g_dpi), IDC_GEN_FULLSCREEN,
                                       ps->hide_taskbar_when_fullscreen);
    y += ui_dip(28, g_dpi);

    g_hShowExitCheck = make_checkbox(g_hPageWnd, L"Restore taskbar visibility when exiting SmartTaskbar++",
                                     padX, y, colW, ui_dip(24, g_dpi), IDC_GEN_SHOW_EXIT,
                                     ps->show_taskbar_when_exit);
    y += ui_dip(28, g_dpi);

    bool startup = startup_is_enabled();
    if (startup != ps->start_on_login) {
        settings_lock();
        g_settings->start_on_login = startup;
        settings_unlock();
        ps->start_on_login = startup;
    }
    g_hStartupCheck = make_checkbox(g_hPageWnd, L"Launch SmartTaskbar++ on Windows Startup",
                                    padX, y, colW, ui_dip(24, g_dpi), IDC_GEN_STARTUP,
                                    startup);
    y += ui_dip(28, g_dpi);

    g_hDisableLargeCheck = make_checkbox(g_hPageWnd, L"Large Screen Override",
                                         padX, y, colW, ui_dip(24, g_dpi), IDC_GEN_DISABLE_LARGE,
                                         !ps->disable_large_screen_override);
    y += ui_dip(24, g_dpi);

    make_label(g_hPageWnd,
               L"Large screen detection keeps the taskbar visible on displays larger than the threshold (useful for presentations).",
               padX + ui_dip(20, g_dpi), y, colW - ui_dip(20, g_dpi), ui_dip(34, g_dpi), g_fSmall, 0, 0);
    y += ui_dip(44, g_dpi);

    make_label(g_hPageWnd,
               L"Tip: You can always open Settings by running SmartTaskbar++ from the Start Menu again.",
               padX, y, colW, ui_dip(20, g_dpi), g_fSmall, 0, 0);
    y += ui_dip(28, g_dpi);

    make_label(g_hPageWnd, L"Large Screen Threshold", padX, y, colW, ui_dip(26, g_dpi), g_fHeader, 0, 0);
    y += ui_dip(30, g_dpi);

    wchar_t threshBuf[64];
    int tVal = (int)ps->large_screen_threshold;
    if (tVal < 10) tVal = 10;
    if (tVal > 85) tVal = 85;
    swprintf(threshBuf, 64, L"Threshold: %d\"", tVal);
    g_hThreshLabel = make_label(g_hPageWnd, threshBuf, padX, y, ui_dip(130, g_dpi), ui_dip(20, g_dpi),
                                g_fRegular, IDC_GEN_THRESH_LABEL, 0);
    g_hThreshDetectedLabel = make_label(g_hPageWnd, L"", padX + ui_dip(134, g_dpi), y + ui_dip(1, g_dpi),
                                        colW - ui_dip(134, g_dpi), ui_dip(20, g_dpi),
                                        g_fSmall, IDC_GEN_THRESH_DETECTED, 0);
    y += ui_dip(24, g_dpi);

    g_hThreshSlider = CreateWindowExW(0, TRACKBAR_CLASSW, L"",
                                      WS_CHILD | WS_VISIBLE | WS_TABSTOP | TBS_HORZ | TBS_AUTOTICKS,
                                      padX, y, ui_dip(360, g_dpi), ui_dip(34, g_dpi),
                                      g_hPageWnd, (HMENU)IDC_GEN_THRESH_SLIDER, g_hInstance, NULL);
    SendMessageW(g_hThreshSlider, TBM_SETRANGE, TRUE, MAKELPARAM(10, 85));
    SendMessageW(g_hThreshSlider, TBM_SETTICFREQ, 5, 0);
    SendMessageW(g_hThreshSlider, TBM_SETPOS, TRUE, tVal);
    ui_attach_jump_slider(g_hThreshSlider);
    y += ui_dip(44, g_dpi);

    make_label(g_hPageWnd, L"Detection Mode:", padX, y, ui_dip(200, g_dpi), ui_dip(20, g_dpi), g_fRegular, 0, 0);
    y += ui_dip(22, g_dpi);

    g_hDetectCombo = make_combo(g_hPageWnd, padX, y, ui_dip(360, g_dpi), ui_dip(140, g_dpi),
                                IDC_GEN_DETECT_COMBO, g_fRegular, WS_VSCROLL);
    SendMessageW(g_hDetectCombo, CB_ADDSTRING, 0, (LPARAM)L"Primary Monitor Only");
    SendMessageW(g_hDetectCombo, CB_ADDSTRING, 0, (LPARAM)L"Any Monitor (Highest)");
    SendMessageW(g_hDetectCombo, CB_SETCURSEL, (WPARAM)(ps->detection_mode == SCREEN_DETECTION_ANY ? 1 : 0), 0);
    y += ui_dip(48, g_dpi);

    sync_large_screen_ui_controls(ps->disable_large_screen_override, tVal, ps->detection_mode);
    free(ps);
    g_contentHeight = y + g_scrollY;
}

static void populate_matrix_editor(const char *effect_name, int custom_idx, const MAGCOLOREFFECT *eff) {
    g_clrListCustomIdx = custom_idx;
    bool is_custom = (custom_idx >= 0);

    if (g_hClrMatName) {
        wchar_t nameW[64] = L"";
        if (effect_name) utf8_to_wide(effect_name, nameW, 64);
        SetWindowTextW(g_hClrMatName, nameW);
        SendMessageW(g_hClrMatName, EM_SETREADONLY, is_custom ? FALSE : TRUE, 0);
    }

    for (int r = 0; r < 5; r++) {
        for (int c = 0; c < 5; c++) {
            if (!g_hClrCells[r][c]) continue;
            float v = eff ? eff->transform[r][c] : ((r == c) ? 1.0f : 0.0f);
            if (fabsf(v) < 0.0000001f) v = 0.0f;
            wchar_t vbuf[32];
            swprintf(vbuf, 32, L"%.7g", (double)v);
            SetWindowTextW(g_hClrCells[r][c], vbuf);
            SendMessageW(g_hClrCells[r][c], EM_SETREADONLY, is_custom ? FALSE : TRUE, 0);
            InvalidateRect(g_hClrCells[r][c], NULL, TRUE);
        }
    }

    if (g_hClrMatName) InvalidateRect(g_hClrMatName, NULL, TRUE);
    if (g_hClrDelBtn) EnableWindow(g_hClrDelBtn, is_custom ? TRUE : FALSE);
    if (g_hClrMatSaveBtn) EnableWindow(g_hClrMatSaveBtn, is_custom ? TRUE : FALSE);
    if (g_hClrMatResetBtn) EnableWindow(g_hClrMatResetBtn, is_custom ? TRUE : FALSE);
}

static void build_color_page(int pageW) {
    int padX = ui_dip(24, g_dpi);
    int y = ui_dip(18, g_dpi) - g_scrollY;
    int colW = pageW - padX * 2;
    if (colW < ui_dip(520, g_dpi)) colW = ui_dip(520, g_dpi);

    AppSettings *ps = (AppSettings *)malloc(sizeof(AppSettings));
    if (!ps) return;
    settings_lock();
    *ps = *g_settings;
    settings_unlock();

    g_clrCachedCustomCount = ps->custom_matrix_count;

    make_label(g_hPageWnd, L"Screen Inversion", padX, y, colW, ui_dip(26, g_dpi), g_fHeader, 0, 0);
    y += ui_dip(30, g_dpi);

    g_hClrEnableCheck = make_checkbox(g_hPageWnd, L"Enable Color Transformation",
                                      padX, y, ui_dip(240, g_dpi), ui_dip(24, g_dpi), IDC_CLR_ENABLE, ps->is_negative_enabled);
    g_hClrSmoothCheck = make_checkbox(g_hPageWnd, L"Smooth transitions",
                                      padX + ui_dip(244, g_dpi), y, ui_dip(146, g_dpi), ui_dip(24, g_dpi), IDC_CLR_SMOOTH, ps->smooth_transitions);
    wchar_t msBuf[16];
    swprintf(msBuf, 16, L"%d", ps->smooth_transition_ms);
    g_hClrSmoothMsEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", msBuf,
                                         WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_NUMBER | ES_CENTER,
                                         padX + ui_dip(394, g_dpi), y + ui_dip(1, g_dpi), ui_dip(48, g_dpi), ui_dip(22, g_dpi),
                                         g_hPageWnd, (HMENU)IDC_CLR_SMOOTH_MS, g_hInstance, NULL);
    SendMessageW(g_hClrSmoothMsEdit, WM_SETFONT, (WPARAM)g_fSmall, FALSE);
    SendMessageW(g_hClrSmoothMsEdit, EM_LIMITTEXT, 4, 0);
    EnableWindow(g_hClrSmoothMsEdit, ps->smooth_transitions ? TRUE : FALSE);
    make_label(g_hPageWnd, L"ms", padX + ui_dip(446, g_dpi), y + ui_dip(4, g_dpi), ui_dip(24, g_dpi), ui_dip(18, g_dpi), g_fSmall, 0, 0);
    y += ui_dip(28, g_dpi);

    g_hClrTempCheck = make_checkbox(g_hPageWnd, L"Color Temperature (Kelvin):",
                                    padX, y + ui_dip(2, g_dpi), ui_dip(200, g_dpi), ui_dip(24, g_dpi),
                                    IDC_CLR_TEMP_ENABLE, ps->color_temp_enabled);
    g_hClrTempSlider = CreateWindowExW(0, TRACKBAR_CLASSW, L"",
                                       WS_CHILD | WS_VISIBLE | WS_TABSTOP | TBS_HORZ | TBS_NOTICKS,
                                       padX + ui_dip(204, g_dpi), y, ui_dip(190, g_dpi), ui_dip(28, g_dpi),
                                       g_hPageWnd, (HMENU)IDC_CLR_TEMP_SLIDER, g_hInstance, NULL);
    SendMessageW(g_hClrTempSlider, TBM_SETRANGE, TRUE, MAKELPARAM(1900, 6500));
    SendMessageW(g_hClrTempSlider, TBM_SETPOS, TRUE, ps->color_temp_kelvin);
    SendMessageW(g_hClrTempSlider, TBM_SETPAGESIZE, 0, 200);
    EnableWindow(g_hClrTempSlider, ps->color_temp_enabled ? TRUE : FALSE);
    ui_attach_jump_slider(g_hClrTempSlider);
    wchar_t kbuf[24];
    swprintf(kbuf, 24, L"%dK", ps->color_temp_kelvin);
    g_hClrTempLabel = make_label(g_hPageWnd, kbuf, padX + ui_dip(400, g_dpi), y + ui_dip(4, g_dpi),
                                 ui_dip(64, g_dpi), ui_dip(20, g_dpi), g_fBold, IDC_CLR_TEMP_LABEL, 0);
    y += ui_dip(36, g_dpi);

    make_label(g_hPageWnd, L"Active Theme & Custom Matrices", padX, y, colW, ui_dip(26, g_dpi), g_fHeader, 0, 0);
    y += ui_dip(28, g_dpi);

    int listW = ui_dip(330, g_dpi);
    int listH = ui_dip(185, g_dpi);
    g_hClrThemeList = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", L"",
                                      WS_CHILD | WS_VISIBLE | WS_TABSTOP | LBS_NOTIFY | WS_VSCROLL | LBS_NOINTEGRALHEIGHT,
                                      padX, y, listW, listH,
                                      g_hPageWnd, (HMENU)IDC_CLR_THEME_LIST, g_hInstance, NULL);
    SendMessageW(g_hClrThemeList, WM_SETFONT, (WPARAM)g_fRegular, FALSE);

    int builtinCount = mag_get_builtin_count();
    int selIdx = 0;
    int selCustomIdx = -1;
    for (int i = 0; i < builtinCount; i++) {
        const char *bname = mag_get_builtin_name(i);
        wchar_t tw[64];
        utf8_to_wide(bname, tw, 64);
        SendMessageW(g_hClrThemeList, LB_ADDSTRING, 0, (LPARAM)tw);
        if (_stricmp(ps->active_color_effect, bname) == 0) {
            selIdx = i;
            selCustomIdx = -1;
        }
    }
    for (int i = 0; i < ps->custom_matrix_count && i < MAX_CUSTOM_MATRICES; i++) {
        wchar_t cw[64], itemW[96];
        utf8_to_wide(ps->custom_matrices[i].name, cw, 64);
        swprintf(itemW, 96, L"[Custom] %ls", cw);
        SendMessageW(g_hClrThemeList, LB_ADDSTRING, 0, (LPARAM)itemW);
        if (_stricmp(ps->active_color_effect, ps->custom_matrices[i].name) == 0) {
            selIdx = builtinCount + i;
            selCustomIdx = i;
        }
    }
    SendMessageW(g_hClrThemeList, LB_SETCURSEL, (WPARAM)selIdx, 0);

    int btnX = padX + listW + ui_dip(16, g_dpi);
    int btnW = ui_dip(155, g_dpi);
    int btnH = ui_dip(30, g_dpi);

    g_hClrNewBtn = CreateWindowExW(0, L"BUTTON", L"+ New Custom",
                                   WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                   btnX, y, btnW, btnH,
                                   g_hPageWnd, (HMENU)IDC_CLR_NEW_CUSTOM, g_hInstance, NULL);
    SendMessageW(g_hClrNewBtn, WM_SETFONT, (WPARAM)g_fRegular, FALSE);

    g_hClrCloneBtn = CreateWindowExW(0, L"BUTTON", L"Clone Selected",
                                     WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                     btnX, y + ui_dip(38, g_dpi), btnW, btnH,
                                     g_hPageWnd, (HMENU)IDC_CLR_CLONE_CUSTOM, g_hInstance, NULL);
    SendMessageW(g_hClrCloneBtn, WM_SETFONT, (WPARAM)g_fRegular, FALSE);

    g_hClrDelBtn = CreateWindowExW(0, L"BUTTON", L"Delete Custom",
                                   WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                   btnX, y + ui_dip(76, g_dpi), btnW, btnH,
                                   g_hPageWnd, (HMENU)IDC_CLR_DEL_CUSTOM, g_hInstance, NULL);
    SendMessageW(g_hClrDelBtn, WM_SETFONT, (WPARAM)g_fRegular, FALSE);

    make_label(g_hPageWnd, L"Built-in presets are read-only. Clone any preset or create a new custom 5x5 matrix.",
               btnX, y + ui_dip(116, g_dpi), colW - (btnX - padX), ui_dip(68, g_dpi), g_fSmall, 0, 0);

    y += listH + ui_dip(18, g_dpi);

    make_label(g_hPageWnd, L"5x5 Color Transformation Matrix", padX, y, colW, ui_dip(24, g_dpi), g_fHeader, 0, 0);
    y += ui_dip(28, g_dpi);

    make_label(g_hPageWnd, L"Name:", padX, y + ui_dip(4, g_dpi), ui_dip(48, g_dpi), ui_dip(20, g_dpi), g_fRegular, 0, 0);
    g_hClrMatName = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                    padX + ui_dip(52, g_dpi), y, ui_dip(220, g_dpi), ui_dip(25, g_dpi),
                                    g_hPageWnd, (HMENU)IDC_CLR_MAT_NAME, g_hInstance, NULL);
    SendMessageW(g_hClrMatName, WM_SETFONT, (WPARAM)g_fRegular, FALSE);
    SendMessageW(g_hClrMatName, EM_LIMITTEXT, 60, 0);
    ui_disable_wheel_scroll(g_hClrMatName, false);

    g_hClrMatSaveBtn = CreateWindowExW(0, L"BUTTON", L"Save Matrix",
                                       WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                       padX + ui_dip(284, g_dpi), y - ui_dip(1, g_dpi), ui_dip(116, g_dpi), ui_dip(27, g_dpi),
                                       g_hPageWnd, (HMENU)IDC_CLR_MAT_SAVE, g_hInstance, NULL);
    SendMessageW(g_hClrMatSaveBtn, WM_SETFONT, (WPARAM)g_fBold, FALSE);

    g_hClrMatResetBtn = CreateWindowExW(0, L"BUTTON", L"Identity",
                                        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                        padX + ui_dip(408, g_dpi), y - ui_dip(1, g_dpi), ui_dip(92, g_dpi), ui_dip(27, g_dpi),
                                        g_hPageWnd, (HMENU)IDC_CLR_MAT_RESET, g_hInstance, NULL);
    SendMessageW(g_hClrMatResetBtn, WM_SETFONT, (WPARAM)g_fSmall, FALSE);
    y += ui_dip(34, g_dpi);

    int rowLblW = ui_dip(54, g_dpi);
    int cellW = ui_dip(82, g_dpi);
    int cellGap = ui_dip(8, g_dpi);
    int cellH = ui_dip(24, g_dpi);
    static const wchar_t * const colHdrs[5] = { L"R", L"G", L"B", L"A", L"W" };
    static const wchar_t * const rowHdrs[5] = { L"Row R", L"Row G", L"Row B", L"Row A", L"Offset" };

    for (int c = 0; c < 5; c++) {
        int cx = padX + rowLblW + c * (cellW + cellGap);
        make_label(g_hPageWnd, colHdrs[c], cx, y, cellW, ui_dip(18, g_dpi), g_fSmall, 0, SS_CENTER);
    }
    y += ui_dip(20, g_dpi);

    for (int r = 0; r < 5; r++) {
        make_label(g_hPageWnd, rowHdrs[r], padX, y + ui_dip(3, g_dpi), rowLblW - ui_dip(4, g_dpi), ui_dip(20, g_dpi), g_fSmall, 0, 0);
        for (int c = 0; c < 5; c++) {
            int cx = padX + rowLblW + c * (cellW + cellGap);
            UINT cid = (UINT)(IDC_CLR_CELL_BASE + r * 5 + c);
            g_hClrCells[r][c] = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"0",
                                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | ES_CENTER,
                                                cx, y, cellW, cellH,
                                                g_hPageWnd, (HMENU)(UINT_PTR)cid, g_hInstance, NULL);
            SendMessageW(g_hClrCells[r][c], WM_SETFONT, (WPARAM)g_fSmall, FALSE);
            ui_disable_wheel_scroll(g_hClrCells[r][c], false);
        }
        y += ui_dip(29, g_dpi);
    }

    y += ui_dip(4, g_dpi);
    make_label(g_hPageWnd, L"Output [R',G',B',A',1] = [R,G,B,A,1] * M. Offset row shifts RGB brightness/inversion.",
               padX, y, colW, ui_dip(24, g_dpi), g_fSmall, 0, 0);
    y += ui_dip(32, g_dpi);

    const char *initEff = (selCustomIdx >= 0) ? ps->custom_matrices[selCustomIdx].name : mag_get_builtin_name(selIdx);
    MAGCOLOREFFECT initFx;
    mag_get_matrix_for_settings(initEff ? initEff : "Negative", ps, &initFx);
    populate_matrix_editor(initEff ? initEff : "Negative", selCustomIdx, &initFx);
    free(ps);

    g_contentHeight = y + g_scrollY;
}

typedef struct {
    int code;
    const wchar_t *label;
} HkInputPreset;

static const HkInputPreset g_hkInputPresets[] = {
    { 0x01, L"VGA 1 (0x01)" },
    { 0x02, L"VGA 2 (0x02)" },
    { 0x03, L"DVI 1 (0x03)" },
    { 0x04, L"DVI 2 (0x04)" },
    { 0x0F, L"DisplayPort 1 (0x0F)" },
    { 0x10, L"DisplayPort 2 (0x10)" },
    { 0x11, L"HDMI 1 (0x11)" },
    { 0x12, L"HDMI 2 (0x12)" },
    { 0x13, L"HDMI 3 (0x13)" },
    { 0x1B, L"USB-C / Alt DP (0x1B)" },
};

static void sync_idle_ui_enabled(bool enabled) {
    BOOL en = enabled ? TRUE : FALSE;
    if (g_hIdleTimeEdit && IsWindow(g_hIdleTimeEdit)) EnableWindow(g_hIdleTimeEdit, en);
    if (g_hIdleTimeUd && IsWindow(g_hIdleTimeUd)) EnableWindow(g_hIdleTimeUd, en);
    if (g_hIdleUnitCombo && IsWindow(g_hIdleUnitCombo)) EnableWindow(g_hIdleUnitCombo, en);
    if (g_hIdleLevelSlider && IsWindow(g_hIdleLevelSlider)) EnableWindow(g_hIdleLevelSlider, en);
}

static void build_brightness_page(int pageW) {
    if (!g_monCtrls || !g_cardCtrls || !g_cardRects || !g_sharedTargetIds) return;
    int padX = ui_dip(24, g_dpi);
    int y = ui_dip(18, g_dpi) - g_scrollY;
    int colW = pageW - padX * 2;
    if (colW < ui_dip(520, g_dpi)) colW = ui_dip(520, g_dpi);

    AppSettings *ps = (AppSettings *)malloc(sizeof(AppSettings));
    KnownMonitorView *known = (KnownMonitorView *)calloc(MAX_KNOWN_MONITORS, sizeof(KnownMonitorView));
    if (!ps || !known) {
        free(ps);
        free(known);
        return;
    }
    settings_lock();
    *ps = *g_settings;
    settings_unlock();

    /* Header row + Unit dropdown */
    make_label(g_hPageWnd, L"Displays, Screen Sizes & Brightness", padX, y, ui_dip(320, g_dpi), ui_dip(26, g_dpi), g_fHeader, 0, 0);
    make_label(g_hPageWnd, L"Display unit:", padX + ui_dip(336, g_dpi), y + ui_dip(4, g_dpi), ui_dip(86, g_dpi), ui_dip(20, g_dpi), g_fSmall, 0, 0);

    HWND hUnitCombo = make_combo(g_hPageWnd, padX + ui_dip(426, g_dpi), y, ui_dip(140, g_dpi), ui_dip(120, g_dpi),
                               IDC_BRI_UNIT_COMBO, g_fRegular, 0);
    SendMessageW(hUnitCombo, CB_ADDSTRING, 0, (LPARAM)L"Percentage (%)");
    SendMessageW(hUnitCombo, CB_ADDSTRING, 0, (LPARAM)L"Points (pts)");
    SendMessageW(hUnitCombo, CB_SETCURSEL, ps->use_points_for_brightness ? 1 : 0, 0);
    y += ui_dip(32, g_dpi);

    g_hBriLinkCheck = make_checkbox(g_hPageWnd, L"Link brightness across all displays",
                                    padX, y, ui_dip(258, g_dpi), ui_dip(24, g_dpi),
                                    IDC_BRI_LINK_CHECK, ps->link_brightness);

    make_label(g_hPageWnd, L"Range behavior:", padX + ui_dip(318, g_dpi), y + ui_dip(4, g_dpi), ui_dip(104, g_dpi), ui_dip(20, g_dpi), g_fSmall, 0, 0);
    g_hBriClampCombo = make_combo(g_hPageWnd, padX + ui_dip(426, g_dpi), y, ui_dip(140, g_dpi), ui_dip(120, g_dpi),
                                  IDC_BRI_CLAMP_MODE, g_fRegular, 0);
    SendMessageW(g_hBriClampCombo, CB_ADDSTRING, 0, (LPARAM)L"Clamp to Min/Max");
    SendMessageW(g_hBriClampCombo, CB_ADDSTRING, 0, (LPARAM)L"Scale 0\x2013" L"100%");
    SendMessageW(g_hBriClampCombo, CB_SETCURSEL, ps->scale_clamped_brightness ? 1 : 0, 0);
    y += ui_dip(28, g_dpi);

    make_label(g_hPageWnd, L"Nicknames, sizes (blank or 0 = Auto), and Min/Max % bounds are saved per monitor.",
               padX, y, colW, ui_dip(20, g_dpi), g_fSmall, 0, 0);
    y += ui_dip(26, g_dpi);

    int knownCount = brightness_get_known_monitors(known, MAX_KNOWN_MONITORS);
    g_briCachedRuleCount = ps->shortcut_count;
    populate_shared_targets(known, knownCount);

    if (knownCount == 0) {
        make_label(g_hPageWnd,
                   L"No displays detected yet.",
                   padX, y, colW, ui_dip(36, g_dpi), g_fRegular, 0, 0);
        y += ui_dip(44, g_dpi);
    } else {
        int c0W = ui_dip(188, g_dpi);
        int c1X = padX + c0W + ui_dip(10, g_dpi);
        int c1W = ui_dip(116, g_dpi);
        int c2X = c1X + c1W + ui_dip(10, g_dpi);
        int c2W = ui_dip(64, g_dpi);
        int c3X = c2X + c2W + ui_dip(12, g_dpi);

        make_label(g_hPageWnd, L"Display", padX, y, c0W, ui_dip(20, g_dpi), g_fBold, 0, 0);
        make_label(g_hPageWnd, L"Nickname", c1X, y, c1W, ui_dip(20, g_dpi), g_fBold, 0, 0);
        make_label(g_hPageWnd, L"Size (\")", c2X, y, c2W, ui_dip(20, g_dpi), g_fBold, 0, 0);
        make_label(g_hPageWnd, L"Status / Brightness", c3X, y, ui_dip(210, g_dpi), ui_dip(20, g_dpi), g_fBold, 0, 0);
        y += ui_dip(26, g_dpi);

        for (int i = 0; i < knownCount && i < MAX_KNOWN_MONITORS; i++) {
            const KnownMonitorView *m = &known[i];
            MonRowCtrls *mc = &g_monCtrls[g_monCtrlCount++];
            memset(mc, 0, sizeof(*mc));
            settings_copy_str(mc->hardware_id, sizeof(mc->hardware_id), m->hardware_id);
            mc->is_connected = m->is_connected;
            mc->supports_brightness = m->supports_brightness;
            mc->clamp_min = m->clamp_min;
            mc->clamp_max = m->clamp_max;

            const wchar_t *typeStr = m->is_internal ? L"Built-in" :
                (m->device_name[0] ? m->device_name : L"External");
            wchar_t subBuf[256];
            if (m->is_connected) {
                if (m->auto_diagonal_inches > 0.0) {
                    swprintf(subBuf, 256, L"(%ls \x2022 Auto: %.1f\")", typeStr, m->auto_diagonal_inches);
                } else {
                    swprintf(subBuf, 256, L"(%ls \x2022 Auto: Unknown)", typeStr);
                }
            } else {
                swprintf(subBuf, 256, L"(%ls \x2022 Disconnected)", typeStr);
            }
            int rowTop = y - ui_dip(4, g_dpi);
            int dispCardW = ui_dip(600, g_dpi);
            if (colW > dispCardW) dispCardW = colW;
            if (dispCardW > pageW - padX * 2) dispCardW = pageW - padX * 2;
            make_label(g_hPageWnd, m->system_model_name, padX + ui_dip(6, g_dpi), y, c0W - ui_dip(6, g_dpi), ui_dip(18, g_dpi), g_fSmall, 0, SS_ENDELLIPSIS);
            make_label(g_hPageWnd, subBuf, padX + ui_dip(6, g_dpi), y + ui_dip(18, g_dpi), c0W - ui_dip(6, g_dpi), ui_dip(18, g_dpi), g_fSmall, 0, SS_ENDELLIPSIS);

            mc->hNickEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", m->nickname,
                                            WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                            c1X, y + ui_dip(4, g_dpi), c1W, ui_dip(24, g_dpi),
                                            g_hPageWnd, (HMENU)(UINT_PTR)(IDC_MON_NICK_BASE + i), g_hInstance, NULL);
            SendMessageW(mc->hNickEdit, WM_SETFONT, (WPARAM)g_fRegular, FALSE);
            SendMessageW(mc->hNickEdit, EM_LIMITTEXT, 63, 0);
            ui_disable_wheel_scroll(mc->hNickEdit, false);

            wchar_t szBuf[32] = L"";
            if (m->custom_diagonal_inches > 0.0) {
                swprintf(szBuf, 32, L"%.1f", m->custom_diagonal_inches);
                size_t slen = wcslen(szBuf);
                if (slen >= 2 && szBuf[slen - 2] == L'.' && szBuf[slen - 1] == L'0') {
                    szBuf[slen - 2] = L'\0';
                }
            }
            mc->hSizeEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", szBuf,
                                            WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | ES_CENTER,
                                            c2X, y + ui_dip(4, g_dpi), c2W, ui_dip(24, g_dpi),
                                            g_hPageWnd, (HMENU)(UINT_PTR)(IDC_MON_SIZE_BASE + i), g_hInstance, NULL);
            SendMessageW(mc->hSizeEdit, WM_SETFONT, (WPARAM)g_fRegular, FALSE);
            SendMessageW(mc->hSizeEdit, EM_LIMITTEXT, 10, 0);
            SendMessageW(mc->hSizeEdit, EM_SETCUEBANNER, FALSE, (LPARAM)L"Auto");
            ui_disable_wheel_scroll(mc->hSizeEdit, false);

            if (m->is_connected && m->supports_brightness) {
                int sliderW = ui_dip(132, g_dpi);
                DWORD trackStyle = WS_CHILD | WS_VISIBLE | WS_TABSTOP | TBS_HORZ | TBS_NOTICKS;
                bool showRange = (!ps->scale_clamped_brightness && (m->clamp_min > 0 || m->clamp_max < 100));
                if (showRange) trackStyle |= TBS_ENABLESELRANGE;

                mc->hSlider = CreateWindowExW(0, TRACKBAR_CLASSW, L"",
                                              trackStyle,
                                              c3X, y + ui_dip(2, g_dpi), sliderW, ui_dip(28, g_dpi),
                                              g_hPageWnd, (HMENU)(UINT_PTR)(IDC_MON_SLIDER_BASE + i), g_hInstance, NULL);
                int uiVal = brightness_hw_to_ui(m->current_brightness, m->clamp_min, m->clamp_max, ps->scale_clamped_brightness);
                SendMessageW(mc->hSlider, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
                if (showRange) {
                    SendMessageW(mc->hSlider, TBM_SETSEL, TRUE, MAKELONG(m->clamp_min, m->clamp_max));
                }
                SendMessageW(mc->hSlider, TBM_SETPOS, TRUE, uiVal);
                SetWindowLongPtrW(mc->hSlider, GWLP_USERDATA, (LONG_PTR)i);
                ui_attach_jump_slider(mc->hSlider);

                wchar_t vbuf[32];
                ui_format_brightness_text(uiVal, ps->use_points_for_brightness, vbuf, 32);
                mc->hValLabel = make_label(g_hPageWnd, vbuf, c3X + sliderW + ui_dip(4, g_dpi), y + ui_dip(6, g_dpi),
                                           ui_dip(52, g_dpi), ui_dip(20, g_dpi), g_fRegular,
                                           (UINT)(IDC_MON_VAL_BASE + i), 0);
            } else if (m->is_connected) {
                make_label(g_hPageWnd, L"Basic display (no DDC/CI)", c3X, y + ui_dip(6, g_dpi), ui_dip(185, g_dpi), ui_dip(20, g_dpi), g_fSmall, 0, 0);
            } else {
                make_label(g_hPageWnd, L"(Offline)", c3X, y + ui_dip(6, g_dpi), ui_dip(62, g_dpi), ui_dip(20, g_dpi), g_fSmall, 0, 0);
                mc->hRemoveBtn = CreateWindowExW(0, L"BUTTON", L"Remove",
                                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                                 c3X + ui_dip(66, g_dpi), y + ui_dip(2, g_dpi), ui_dip(72, g_dpi), ui_dip(24, g_dpi),
                                                 g_hPageWnd, (HMENU)(UINT_PTR)(IDC_MON_REMOVE_BASE + i), g_hInstance, NULL);
                SendMessageW(mc->hRemoveBtn, WM_SETFONT, (WPARAM)g_fSmall, FALSE);
            }

            if (m->supports_brightness || !m->is_connected) {
                int r2Y = y + ui_dip(34, g_dpi);
                make_label(g_hPageWnd, L"Min (%):", c1X, r2Y + ui_dip(2, g_dpi), ui_dip(52, g_dpi), ui_dip(18, g_dpi), g_fSmall, 0, 0);
                wchar_t minBuf[16], maxBuf[16];
                swprintf(minBuf, 16, L"%d", m->clamp_min);
                swprintf(maxBuf, 16, L"%d", m->clamp_max);
                mc->hMinEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", minBuf,
                                               WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_NUMBER | ES_CENTER,
                                               c1X + ui_dip(54, g_dpi), r2Y, ui_dip(42, g_dpi), ui_dip(21, g_dpi),
                                               g_hPageWnd, (HMENU)(UINT_PTR)(IDC_MON_MIN_BASE + i), g_hInstance, NULL);
                SendMessageW(mc->hMinEdit, WM_SETFONT, (WPARAM)g_fSmall, FALSE);
                SendMessageW(mc->hMinEdit, EM_LIMITTEXT, 3, 0);
                ui_disable_wheel_scroll(mc->hMinEdit, false);

                make_label(g_hPageWnd, L"Max (%):", c1X + ui_dip(110, g_dpi), r2Y + ui_dip(2, g_dpi), ui_dip(56, g_dpi), ui_dip(18, g_dpi), g_fSmall, 0, 0);
                mc->hMaxEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", maxBuf,
                                               WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_NUMBER | ES_CENTER,
                                               c1X + ui_dip(168, g_dpi), r2Y, ui_dip(42, g_dpi), ui_dip(21, g_dpi),
                                               g_hPageWnd, (HMENU)(UINT_PTR)(IDC_MON_MAX_BASE + i), g_hInstance, NULL);
                SendMessageW(mc->hMaxEdit, WM_SETFONT, (WPARAM)g_fSmall, FALSE);
                SendMessageW(mc->hMaxEdit, EM_LIMITTEXT, 3, 0);
                ui_disable_wheel_scroll(mc->hMaxEdit, false);
                y += ui_dip(60, g_dpi);
            } else {
                y += ui_dip(40, g_dpi);
            }
            if (g_cardRects && g_cardRectCount < MAX_SHORTCUT_RULES + MAX_KNOWN_MONITORS) {
                RECT rcDisp;
                rcDisp.left = padX;
                rcDisp.top = rowTop;
                rcDisp.right = padX + dispCardW;
                rcDisp.bottom = y - ui_dip(4, g_dpi);
                g_cardRects[g_cardRectCount].card_rect = rcDisp;
                g_cardRects[g_cardRectCount].shaded = ((i % 2) == 1);
                g_cardRectCount++;
            }
            y += ui_dip(4, g_dpi);
        }
    }

    y += ui_dip(12, g_dpi);
    make_label(g_hPageWnd, L"Hotkeys", padX, y, colW, ui_dip(26, g_dpi), g_fHeader, 0, 0);
    y += ui_dip(28, g_dpi);
    make_label(g_hPageWnd, L"Adjust brightness, contrast, volume, power state, or input source using global shortcuts.",
               padX, y, colW, ui_dip(20, g_dpi), g_fSmall, 0, 0);
    y += ui_dip(26, g_dpi);

    if (ps->shortcut_count == 0) {
        make_label(g_hPageWnd, L"No hotkeys configured yet. Click '+ Add Hotkey' below to set up a shortcut.",
                   padX, y, colW, ui_dip(24, g_dpi), g_fSmall, 0, 0);
        y += ui_dip(32, g_dpi);
    } else {
        int cardW = ui_dip(600, g_dpi);
        if (colW > cardW) cardW = colW;
        if (cardW > pageW - padX * 2) cardW = pageW - padX * 2;
        int cardH = ui_dip(108, g_dpi);

        for (int i = 0; i < ps->shortcut_count && i < MAX_SHORTCUT_RULES; i++) {
            const BrightnessShortcutRule *r = &ps->shortcuts[i];
            HotkeyCardCtrls *cc = &g_cardCtrls[g_cardCtrlCount++];
            memset(cc, 0, sizeof(*cc));
            cc->rule_index = i;
            strncpy(cc->rule_id, r->id, sizeof(cc->rule_id) - 1);

            RECT rcCard;
            rcCard.left = padX;
            rcCard.top = y;
            rcCard.right = padX + cardW;
            rcCard.bottom = y + cardH;
            if (g_cardRects && g_cardRectCount < MAX_SHORTCUT_RULES + MAX_KNOWN_MONITORS) {
                g_cardRects[g_cardRectCount].card_rect = rcCard;
                g_cardRects[g_cardRectCount].shaded = ((i % 2) == 1);
                g_cardRectCount++;
            }

            int inX = padX + ui_dip(10, g_dpi);
            int row1Y = y + ui_dip(9, g_dpi);

            /* Row 1: Hotkey Input Box, Clear, Status, Delete */
            cc->hHotkeyBox = CreateWindowExW(0, HOTKEYBOX_CLASS, L"",
                                             WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                                             inX, row1Y, ui_dip(170, g_dpi), ui_dip(25, g_dpi),
                                             g_hPageWnd, (HMENU)(UINT_PTR)(IDC_HK_BOX_BASE + i), g_hInstance, NULL);
            if (r->accelerator[0]) {
                wchar_t accW[128];
                utf8_to_wide(r->accelerator, accW, 128);
                SetWindowTextW(cc->hHotkeyBox, accW);
            }

            cc->hClearBtn = CreateWindowExW(0, L"BUTTON", L"Clear",
                                            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                            inX + ui_dip(178, g_dpi), row1Y, ui_dip(60, g_dpi), ui_dip(25, g_dpi),
                                            g_hPageWnd, (HMENU)(UINT_PTR)(IDC_HK_CLEAR_BASE + i), g_hInstance, NULL);
            SendMessageW(cc->hClearBtn, WM_SETFONT, (WPARAM)g_fSmall, FALSE);

            int delW = ui_dip(68, g_dpi);
            int delX = rcCard.right - ui_dip(10, g_dpi) - delW;
            int statusX = inX + ui_dip(248, g_dpi);
            int statusW = delX - statusX - ui_dip(8, g_dpi);
            if (statusW < ui_dip(60, g_dpi)) statusW = ui_dip(60, g_dpi);

            cc->hStatusLabel = make_label(g_hPageWnd, L"", statusX, row1Y + ui_dip(4, g_dpi),
                                          statusW, ui_dip(20, g_dpi), g_fBold, 0, 0);
            update_card_status_label(cc);

            cc->hDeleteBtn = CreateWindowExW(0, L"BUTTON", L"Delete",
                                             WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                             delX, row1Y, delW, ui_dip(25, g_dpi),
                                             g_hPageWnd, (HMENU)(UINT_PTR)(IDC_HK_DELETE_BASE + i), g_hInstance, NULL);
            SendMessageW(cc->hDeleteBtn, WM_SETFONT, (WPARAM)g_fSmall, FALSE);

            /* Row 2: Control (Feature) & Target Monitor */
            int row2Y = y + ui_dip(40, g_dpi);
            int curX = inX;

            make_label(g_hPageWnd, L"Control:", curX, row2Y + ui_dip(4, g_dpi), ui_dip(48, g_dpi), ui_dip(20, g_dpi), g_fSmall, 0, 0);
            curX += ui_dip(50, g_dpi);

            cc->hFeatureCombo = make_combo(g_hPageWnd, curX, row2Y, ui_dip(136, g_dpi), ui_dip(160, g_dpi),
                                           (UINT)(IDC_HK_FEATURE_BASE + i), g_fSmall, 0);
            SendMessageW(cc->hFeatureCombo, CB_ADDSTRING, 0, (LPARAM)L"Brightness");
            SendMessageW(cc->hFeatureCombo, CB_ADDSTRING, 0, (LPARAM)L"Contrast");
            SendMessageW(cc->hFeatureCombo, CB_ADDSTRING, 0, (LPARAM)L"Speaker Volume");
            SendMessageW(cc->hFeatureCombo, CB_ADDSTRING, 0, (LPARAM)L"Power Mode");
            SendMessageW(cc->hFeatureCombo, CB_ADDSTRING, 0, (LPARAM)L"Input Source");
            int featSel = (int)r->feature;
            if (featSel < 0 || featSel > 4) featSel = 0;
            SendMessageW(cc->hFeatureCombo, CB_SETCURSEL, (WPARAM)featSel, 0);
            curX += ui_dip(148, g_dpi);

            make_label(g_hPageWnd, L"Target:", curX, row2Y + ui_dip(4, g_dpi), ui_dip(46, g_dpi), ui_dip(20, g_dpi), g_fSmall, 0, 0);
            curX += ui_dip(48, g_dpi);

            int targetW = rcCard.right - ui_dip(10, g_dpi) - curX;
            if (targetW < ui_dip(145, g_dpi)) targetW = ui_dip(145, g_dpi);
            if (targetW > ui_dip(260, g_dpi)) targetW = ui_dip(260, g_dpi);
            cc->hTargetCombo = make_combo(g_hPageWnd, curX, row2Y, targetW, ui_dip(180, g_dpi),
                                          (UINT)(IDC_HK_TARGET_BASE + i), g_fSmall, WS_VSCROLL);

            SendMessageW(cc->hTargetCombo, CB_ADDSTRING, 0, (LPARAM)L"All Displays");
            int selTgt = (_stricmp(r->target_monitor_id, "ALL") == 0 || !r->target_monitor_id[0]) ? 0 : -1;
            cc->target_count = 1;

            for (int m = 0; m < knownCount && cc->target_count < g_sharedTargetCount; m++) {
                wchar_t label[192];
                format_monitor_target_label(&known[m], label, 192);
                SendMessageW(cc->hTargetCombo, CB_ADDSTRING, 0, (LPARAM)label);
                if (selTgt == -1 && _stricmp(r->target_monitor_id, known[m].hardware_id) == 0) {
                    selTgt = cc->target_count;
                }
                cc->target_count++;
            }
            if (selTgt == -1) {
                wchar_t unk[160], hwW[128];
                utf8_to_wide(r->target_monitor_id, hwW, 128);
                swprintf(unk, 160, L"Display (%ls)", hwW);
                settings_copy_str(cc->extra_target_id, sizeof(cc->extra_target_id), r->target_monitor_id);
                SendMessageW(cc->hTargetCombo, CB_ADDSTRING, 0, (LPARAM)unk);
                selTgt = cc->target_count;
                cc->target_count++;
            }
            SendMessageW(cc->hTargetCombo, CB_SETCURSEL, (WPARAM)selTgt, 0);

            /* Row 3: Action + Value/Unit OR Power Mode OR Input Source selector */
            int row3Y = y + ui_dip(72, g_dpi);
            curX = inX;

            make_label(g_hPageWnd, L"Action:", curX, row3Y + ui_dip(4, g_dpi), ui_dip(48, g_dpi), ui_dip(20, g_dpi), g_fSmall, 0, 0);
            curX += ui_dip(50, g_dpi);

            if (r->feature == DDC_FEATURE_POWER_MODE) {
                cc->hActionCombo = make_combo(g_hPageWnd, curX, row3Y, ui_dip(136, g_dpi), ui_dip(120, g_dpi),
                                              (UINT)(IDC_HK_ACTION_BASE + i), g_fSmall, 0);
                SendMessageW(cc->hActionCombo, CB_ADDSTRING, 0, (LPARAM)L"Set to (=)");
                SendMessageW(cc->hActionCombo, CB_ADDSTRING, 0, (LPARAM)L"Toggle (On/Off)");
                int pActSel = (r->action == SHORTCUT_TOGGLE) ? 1 : 0;
                SendMessageW(cc->hActionCombo, CB_SETCURSEL, (WPARAM)pActSel, 0);
                curX += ui_dip(148, g_dpi);

                make_label(g_hPageWnd, L"Mode:", curX, row3Y + ui_dip(4, g_dpi), ui_dip(42, g_dpi), ui_dip(20, g_dpi), g_fSmall, 0, 0);
                curX += ui_dip(46, g_dpi);

                cc->hPowerCombo = make_combo(g_hPageWnd, curX, row3Y, ui_dip(160, g_dpi), ui_dip(150, g_dpi),
                                             (UINT)(IDC_HK_POWER_BASE + i), g_fSmall, 0);
                SendMessageW(cc->hPowerCombo, CB_ADDSTRING, 0, (LPARAM)L"On (0x01)");
                SendMessageW(cc->hPowerCombo, CB_ADDSTRING, 0, (LPARAM)L"Standby (0x02)");
                SendMessageW(cc->hPowerCombo, CB_ADDSTRING, 0, (LPARAM)L"Suspend (0x03)");
                SendMessageW(cc->hPowerCombo, CB_ADDSTRING, 0, (LPARAM)L"Off / DPMS (0x04)");
                SendMessageW(cc->hPowerCombo, CB_ADDSTRING, 0, (LPARAM)L"Hard Off (0x05)");
                int pModeSel = (r->value >= 1 && r->value <= 5) ? (r->value - 1) : 3;
                SendMessageW(cc->hPowerCombo, CB_SETCURSEL, (WPARAM)pModeSel, 0);
                EnableWindow(cc->hPowerCombo, (pActSel == 0) ? TRUE : FALSE);
            } else if (r->feature == DDC_FEATURE_INPUT_SOURCE) {
                cc->hActionCombo = make_combo(g_hPageWnd, curX, row3Y, ui_dip(106, g_dpi), ui_dip(120, g_dpi),
                                              (UINT)(IDC_HK_ACTION_BASE + i), g_fSmall, 0);
                SendMessageW(cc->hActionCombo, CB_ADDSTRING, 0, (LPARAM)L"Switch to");
                SendMessageW(cc->hActionCombo, CB_SETCURSEL, 0, 0);
                EnableWindow(cc->hActionCombo, FALSE);
                curX += ui_dip(116, g_dpi);

                make_label(g_hPageWnd, L"Input:", curX, row3Y + ui_dip(4, g_dpi), ui_dip(42, g_dpi), ui_dip(20, g_dpi), g_fSmall, 0, 0);
                curX += ui_dip(44, g_dpi);

                cc->hPowerCombo = make_combo(g_hPageWnd, curX, row3Y, ui_dip(156, g_dpi), ui_dip(200, g_dpi),
                                             (UINT)(IDC_HK_POWER_BASE + i), g_fSmall, WS_VSCROLL);
                int numPresets = (int)(sizeof(g_hkInputPresets) / sizeof(g_hkInputPresets[0]));
                int inpSel = -1;
                for (int p = 0; p < numPresets; p++) {
                    SendMessageW(cc->hPowerCombo, CB_ADDSTRING, 0, (LPARAM)g_hkInputPresets[p].label);
                    if (r->value == g_hkInputPresets[p].code) inpSel = p;
                }
                SendMessageW(cc->hPowerCombo, CB_ADDSTRING, 0, (LPARAM)L"Custom VCP...");
                bool isCustom = (inpSel < 0);
                if (isCustom) inpSel = numPresets;
                SendMessageW(cc->hPowerCombo, CB_SETCURSEL, (WPARAM)inpSel, 0);
                curX += ui_dip(164, g_dpi);

                wchar_t cBuf[16];
                swprintf(cBuf, 16, L"%d", (r->value >= 1 && r->value <= 255) ? r->value : 15);
                cc->hInputCustomEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", cBuf,
                                                       WS_CHILD | (isCustom ? WS_VISIBLE : 0) | WS_TABSTOP | ES_NUMBER | ES_CENTER,
                                                       curX, row3Y, ui_dip(52, g_dpi), ui_dip(23, g_dpi),
                                                       g_hPageWnd, (HMENU)(UINT_PTR)(IDC_HK_INPUT_CUSTOM_BASE + i), g_hInstance, NULL);
                SendMessageW(cc->hInputCustomEdit, WM_SETFONT, (WPARAM)g_fSmall, FALSE);
                SendMessageW(cc->hInputCustomEdit, EM_LIMITTEXT, 3, 0);
                ui_disable_wheel_scroll(cc->hInputCustomEdit, false);
            } else {
                cc->hActionCombo = make_combo(g_hPageWnd, curX, row3Y, ui_dip(112, g_dpi), ui_dip(120, g_dpi),
                                              (UINT)(IDC_HK_ACTION_BASE + i), g_fSmall, 0);
                SendMessageW(cc->hActionCombo, CB_ADDSTRING, 0, (LPARAM)L"Increase (+)");
                SendMessageW(cc->hActionCombo, CB_ADDSTRING, 0, (LPARAM)L"Decrease (-)");
                SendMessageW(cc->hActionCombo, CB_ADDSTRING, 0, (LPARAM)L"Set to (=)");
                int actSel = (int)r->action;
                if (actSel < 0 || actSel > 2) actSel = 0;
                SendMessageW(cc->hActionCombo, CB_SETCURSEL, (WPARAM)actSel, 0);
                curX += ui_dip(124, g_dpi);

                make_label(g_hPageWnd, L"Amount:", curX, row3Y + ui_dip(4, g_dpi), ui_dip(52, g_dpi), ui_dip(20, g_dpi), g_fSmall, 0, 0);
                curX += ui_dip(54, g_dpi);

                cc->hValEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                               WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_NUMBER | ES_RIGHT,
                                               curX, row3Y, ui_dip(56, g_dpi), ui_dip(23, g_dpi),
                                               g_hPageWnd, (HMENU)(UINT_PTR)(IDC_HK_VAL_BASE + i), g_hInstance, NULL);
                SendMessageW(cc->hValEdit, WM_SETFONT, (WPARAM)g_fSmall, FALSE);
                SendMessageW(cc->hValEdit, EM_LIMITTEXT, 4, 0);

                cc->hUpDown = CreateWindowExW(0, UPDOWN_CLASSW, L"",
                                              WS_CHILD | WS_VISIBLE | UDS_SETBUDDYINT | UDS_ALIGNRIGHT | UDS_ARROWKEYS | UDS_NOTHOUSANDS,
                                              0, 0, 0, 0,
                                              g_hPageWnd, (HMENU)(UINT_PTR)(IDC_HK_UPDOWN_BASE + i), g_hInstance, NULL);
                SendMessageW(cc->hUpDown, UDM_SETBUDDY, (WPARAM)cc->hValEdit, 0);
                SendMessageW(cc->hUpDown, UDM_SETRANGE32, (r->action == SHORTCUT_SET_TO) ? 0 : 1, 100);
                SendMessageW(cc->hUpDown, UDM_SETPOS32, 0, r->value);
                ui_disable_wheel_scroll(cc->hUpDown, false);
                ui_disable_wheel_scroll(cc->hValEdit, false);
                curX += ui_dip(64, g_dpi);

                cc->hUnitCombo = make_combo(g_hPageWnd, curX, row3Y, ui_dip(56, g_dpi), ui_dip(90, g_dpi),
                                            (UINT)(IDC_HK_UNIT_BASE + i), g_fSmall, 0);
                SendMessageW(cc->hUnitCombo, CB_ADDSTRING, 0, (LPARAM)L"%");
                SendMessageW(cc->hUnitCombo, CB_ADDSTRING, 0, (LPARAM)L"pts");
                SendMessageW(cc->hUnitCombo, CB_SETCURSEL, (strcmp(r->unit, "pts") == 0) ? 1 : 0, 0);
            }

            y += cardH + ui_dip(10, g_dpi);
        }
    }

    HWND hAddBtn = CreateWindowExW(0, L"BUTTON", L"+ Add Hotkey",
                                   WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                   padX, y + ui_dip(4, g_dpi), ui_dip(130, g_dpi), ui_dip(32, g_dpi),
                                   g_hPageWnd, (HMENU)IDC_BRI_ADD_HOTKEY, g_hInstance, NULL);
    SendMessageW(hAddBtn, WM_SETFONT, (WPARAM)g_fBold, FALSE);
    y += ui_dip(52, g_dpi);

    free(known);
    free(ps);
    g_contentHeight = y + g_scrollY;
}

static void build_schedule_idle_page(int pageW) {
    int padX = ui_dip(24, g_dpi);
    int y = ui_dip(18, g_dpi) - g_scrollY;
    int colW = pageW - padX * 2;
    if (colW < ui_dip(520, g_dpi)) colW = ui_dip(520, g_dpi);

    AppSettings *ps = (AppSettings *)malloc(sizeof(AppSettings));
    KnownMonitorView *known = (KnownMonitorView *)calloc(MAX_KNOWN_MONITORS, sizeof(KnownMonitorView));
    if (!ps || !known) {
        free(ps);
        free(known);
        return;
    }
    settings_lock();
    *ps = *g_settings;
    settings_unlock();

    /* Section 1: Idle Dimming */
    make_label(g_hPageWnd, L"Idle Dimming", padX, y, colW, ui_dip(26, g_dpi), g_fHeader, 0, 0);
    y += ui_dip(30, g_dpi);

    g_hIdleEnableCheck = make_checkbox(g_hPageWnd, L"Dim displays automatically when idle",
                                       padX, y, colW, ui_dip(24, g_dpi), IDC_IDLE_ENABLE, ps->idle_dim_enabled);
    y += ui_dip(30, g_dpi);

    bool useSec = (ps->idle_dim_timeout_sec < 60 || (ps->idle_dim_timeout_sec % 60) != 0);
    int timeDisplay = useSec ? ps->idle_dim_timeout_sec : (ps->idle_dim_timeout_sec / 60);
    if (timeDisplay < 1) timeDisplay = 1;

    make_label(g_hPageWnd, L"Idle timeout:", padX, y + ui_dip(4, g_dpi), ui_dip(92, g_dpi), ui_dip(20, g_dpi), g_fRegular, 0, 0);
    g_hIdleTimeEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                      WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_NUMBER | ES_RIGHT,
                                      padX + ui_dip(96, g_dpi), y, ui_dip(64, g_dpi), ui_dip(25, g_dpi),
                                      g_hPageWnd, (HMENU)IDC_IDLE_TIME_EDIT, g_hInstance, NULL);
    SendMessageW(g_hIdleTimeEdit, WM_SETFONT, (WPARAM)g_fRegular, FALSE);
    SendMessageW(g_hIdleTimeEdit, EM_LIMITTEXT, 5, 0);

    g_hIdleTimeUd = CreateWindowExW(0, UPDOWN_CLASSW, L"",
                                    WS_CHILD | WS_VISIBLE | UDS_SETBUDDYINT | UDS_ALIGNRIGHT | UDS_ARROWKEYS | UDS_NOTHOUSANDS,
                                    0, 0, 0, 0,
                                    g_hPageWnd, (HMENU)IDC_IDLE_TIME_UD, g_hInstance, NULL);
    SendMessageW(g_hIdleTimeUd, UDM_SETBUDDY, (WPARAM)g_hIdleTimeEdit, 0);
    SendMessageW(g_hIdleTimeUd, UDM_SETRANGE32, useSec ? 10 : 1, useSec ? 86400 : 1440);
    SendMessageW(g_hIdleTimeUd, UDM_SETPOS32, 0, timeDisplay);
    ui_disable_wheel_scroll(g_hIdleTimeEdit, false);
    ui_disable_wheel_scroll(g_hIdleTimeUd, false);

    g_hIdleUnitCombo = make_combo(g_hPageWnd, padX + ui_dip(168, g_dpi), y, ui_dip(106, g_dpi), ui_dip(90, g_dpi),
                                  IDC_IDLE_UNIT_COMBO, g_fRegular, 0);
    SendMessageW(g_hIdleUnitCombo, CB_ADDSTRING, 0, (LPARAM)L"Minutes");
    SendMessageW(g_hIdleUnitCombo, CB_ADDSTRING, 0, (LPARAM)L"Seconds");
    SendMessageW(g_hIdleUnitCombo, CB_SETCURSEL, useSec ? 1 : 0, 0);
    y += ui_dip(36, g_dpi);

    make_label(g_hPageWnd, L"Dim brightness to:", padX, y + ui_dip(4, g_dpi), ui_dip(124, g_dpi), ui_dip(20, g_dpi), g_fRegular, 0, 0);
    g_hIdleLevelSlider = CreateWindowExW(0, TRACKBAR_CLASSW, L"",
                                         WS_CHILD | WS_VISIBLE | WS_TABSTOP | TBS_HORZ | TBS_NOTICKS,
                                         padX + ui_dip(128, g_dpi), y, ui_dip(190, g_dpi), ui_dip(28, g_dpi),
                                         g_hPageWnd, (HMENU)IDC_IDLE_LEVEL_SLIDER, g_hInstance, NULL);
    SendMessageW(g_hIdleLevelSlider, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
    SendMessageW(g_hIdleLevelSlider, TBM_SETPOS, TRUE, ps->idle_dim_level);
    ui_attach_jump_slider(g_hIdleLevelSlider);

    wchar_t idleLvlBuf[16];
    swprintf(idleLvlBuf, 16, L"%d%%", ps->idle_dim_level);
    g_hIdleLevelLabel = make_label(g_hPageWnd, idleLvlBuf, padX + ui_dip(326, g_dpi), y + ui_dip(4, g_dpi),
                                   ui_dip(52, g_dpi), ui_dip(20, g_dpi), g_fBold, IDC_IDLE_LEVEL_LABEL, 0);
    y += ui_dip(30, g_dpi);

    make_label(g_hPageWnd,
               L"Monitors dim after inactivity and restore immediately on mouse or keyboard input. Disabling stops the timer.",
               padX, y, colW, ui_dip(20, g_dpi), g_fSmall, 0, 0);
    y += ui_dip(34, g_dpi);
    sync_idle_ui_enabled(ps->idle_dim_enabled);

    /* Section 2: Time-of-Day Schedules */
    make_label(g_hPageWnd, L"Time-of-Day Schedules", padX, y, colW, ui_dip(26, g_dpi), g_fHeader, 0, 0);
    y += ui_dip(30, g_dpi);

    g_hSchedEnableCheck = make_checkbox(g_hPageWnd, L"Enable time-of-day brightness & color schedules",
                                        padX, y, colW, ui_dip(24, g_dpi), IDC_SCHED_ENABLE, ps->schedules_enabled);
    y += ui_dip(26, g_dpi);

    make_label(g_hPageWnd,
               L"Rules run once when your local clock reaches the configured time. Disabling stops the schedule timer.",
               padX, y, colW, ui_dip(20, g_dpi), g_fSmall, 0, 0);
    y += ui_dip(28, g_dpi);

    int knownCount = brightness_get_known_monitors(known, MAX_KNOWN_MONITORS);
    populate_shared_targets(known, knownCount);

    if (ps->schedule_count == 0) {
        make_label(g_hPageWnd, L"No schedules configured yet. Click '+ Add Schedule' below to add one.",
                   padX, y, colW, ui_dip(24, g_dpi), g_fSmall, 0, 0);
        y += ui_dip(32, g_dpi);
    } else {
        g_schedCtrls = (SchedCardCtrls *)calloc(MAX_SCHEDULE_RULES, sizeof(SchedCardCtrls));
        if (g_schedCtrls) {
            int cardW = ui_dip(600, g_dpi);
            if (colW > cardW) cardW = colW;
            if (cardW > pageW - padX * 2) cardW = pageW - padX * 2;
            int cardH = ui_dip(78, g_dpi);

            for (int i = 0; i < ps->schedule_count && i < MAX_SCHEDULE_RULES; i++) {
                const BrightnessScheduleRule *sr = &ps->schedules[i];
                SchedCardCtrls *sc = &g_schedCtrls[g_schedCtrlCount++];
                memset(sc, 0, sizeof(*sc));
                settings_copy_str(sc->rule_id, sizeof(sc->rule_id), sr->id);

                RECT rcCard;
                rcCard.left = padX;
                rcCard.top = y;
                rcCard.right = padX + cardW;
                rcCard.bottom = y + cardH;
                if (g_cardRects && g_cardRectCount < MAX_SHORTCUT_RULES + MAX_KNOWN_MONITORS) {
                g_cardRects[g_cardRectCount].card_rect = rcCard;
                g_cardRects[g_cardRectCount].shaded = ((i % 2) == 1);
                g_cardRectCount++;
            }

                int inX = padX + ui_dip(10, g_dpi);
                int row1Y = y + ui_dip(9, g_dpi);
                int curX = inX;

                sc->hEnableCheck = make_checkbox(g_hPageWnd, L"Enabled", curX, row1Y + ui_dip(2, g_dpi),
                                                 ui_dip(74, g_dpi), ui_dip(22, g_dpi),
                                                 (UINT)(IDC_SCHED_EN_BASE + i), sr->enabled);
                SendMessageW(sc->hEnableCheck, WM_SETFONT, (WPARAM)g_fSmall, FALSE);
                curX += ui_dip(80, g_dpi);

                make_label(g_hPageWnd, L"Time:", curX, row1Y + ui_dip(4, g_dpi), ui_dip(36, g_dpi), ui_dip(20, g_dpi), g_fSmall, 0, 0);
                curX += ui_dip(38, g_dpi);

                sc->hHourEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_NUMBER | ES_CENTER,
                                                curX, row1Y, ui_dip(44, g_dpi), ui_dip(23, g_dpi),
                                                g_hPageWnd, (HMENU)(UINT_PTR)(IDC_SCHED_HR_BASE + i), g_hInstance, NULL);
                SendMessageW(sc->hHourEdit, WM_SETFONT, (WPARAM)g_fSmall, FALSE);
                SendMessageW(sc->hHourEdit, EM_LIMITTEXT, 2, 0);
                sc->hHourUd = CreateWindowExW(0, UPDOWN_CLASSW, L"",
                                              WS_CHILD | WS_VISIBLE | UDS_SETBUDDYINT | UDS_ALIGNRIGHT | UDS_ARROWKEYS | UDS_NOTHOUSANDS,
                                              0, 0, 0, 0,
                                              g_hPageWnd, (HMENU)(UINT_PTR)(IDC_SCHED_HR_UD_BASE + i), g_hInstance, NULL);
                SendMessageW(sc->hHourUd, UDM_SETBUDDY, (WPARAM)sc->hHourEdit, 0);
                SendMessageW(sc->hHourUd, UDM_SETRANGE32, 0, 23);
                SendMessageW(sc->hHourUd, UDM_SETPOS32, 0, sr->hour);
                wchar_t hrBuf[8];
                swprintf(hrBuf, 8, L"%02d", sr->hour);
                SetWindowTextW(sc->hHourEdit, hrBuf);
                ui_disable_wheel_scroll(sc->hHourEdit, false);
                ui_disable_wheel_scroll(sc->hHourUd, false);
                curX += ui_dip(47, g_dpi);

                make_label(g_hPageWnd, L":", curX, row1Y + ui_dip(3, g_dpi), ui_dip(8, g_dpi), ui_dip(20, g_dpi), g_fBold, 0, SS_CENTER);
                curX += ui_dip(10, g_dpi);

                sc->hMinEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                               WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_NUMBER | ES_CENTER,
                                               curX, row1Y, ui_dip(44, g_dpi), ui_dip(23, g_dpi),
                                               g_hPageWnd, (HMENU)(UINT_PTR)(IDC_SCHED_MIN_BASE + i), g_hInstance, NULL);
                SendMessageW(sc->hMinEdit, WM_SETFONT, (WPARAM)g_fSmall, FALSE);
                SendMessageW(sc->hMinEdit, EM_LIMITTEXT, 2, 0);
                sc->hMinUd = CreateWindowExW(0, UPDOWN_CLASSW, L"",
                                             WS_CHILD | WS_VISIBLE | UDS_SETBUDDYINT | UDS_ALIGNRIGHT | UDS_ARROWKEYS | UDS_NOTHOUSANDS,
                                             0, 0, 0, 0,
                                             g_hPageWnd, (HMENU)(UINT_PTR)(IDC_SCHED_MIN_UD_BASE + i), g_hInstance, NULL);
                SendMessageW(sc->hMinUd, UDM_SETBUDDY, (WPARAM)sc->hMinEdit, 0);
                SendMessageW(sc->hMinUd, UDM_SETRANGE32, 0, 59);
                SendMessageW(sc->hMinUd, UDM_SETPOS32, 0, sr->minute);
                wchar_t minBuf[8];
                swprintf(minBuf, 8, L"%02d", sr->minute);
                SetWindowTextW(sc->hMinEdit, minBuf);
                ui_disable_wheel_scroll(sc->hMinEdit, false);
                ui_disable_wheel_scroll(sc->hMinUd, false);
                curX += ui_dip(56, g_dpi);

                make_label(g_hPageWnd, L"Brightness:", curX, row1Y + ui_dip(4, g_dpi), ui_dip(66, g_dpi), ui_dip(20, g_dpi), g_fSmall, 0, 0);
                curX += ui_dip(68, g_dpi);

                sc->hBriEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                               WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_NUMBER | ES_RIGHT,
                                               curX, row1Y, ui_dip(50, g_dpi), ui_dip(23, g_dpi),
                                               g_hPageWnd, (HMENU)(UINT_PTR)(IDC_SCHED_BRI_BASE + i), g_hInstance, NULL);
                SendMessageW(sc->hBriEdit, WM_SETFONT, (WPARAM)g_fSmall, FALSE);
                SendMessageW(sc->hBriEdit, EM_LIMITTEXT, 3, 0);
                sc->hBriUd = CreateWindowExW(0, UPDOWN_CLASSW, L"",
                                             WS_CHILD | WS_VISIBLE | UDS_SETBUDDYINT | UDS_ALIGNRIGHT | UDS_ARROWKEYS | UDS_NOTHOUSANDS,
                                             0, 0, 0, 0,
                                             g_hPageWnd, (HMENU)(UINT_PTR)(IDC_SCHED_BRI_UD_BASE + i), g_hInstance, NULL);
                SendMessageW(sc->hBriUd, UDM_SETBUDDY, (WPARAM)sc->hBriEdit, 0);
                SendMessageW(sc->hBriUd, UDM_SETRANGE32, 0, 100);
                SendMessageW(sc->hBriUd, UDM_SETPOS32, 0, sr->brightness);
                ui_disable_wheel_scroll(sc->hBriEdit, false);
                ui_disable_wheel_scroll(sc->hBriUd, false);
                curX += ui_dip(54, g_dpi);
                make_label(g_hPageWnd, L"%", curX, row1Y + ui_dip(4, g_dpi), ui_dip(16, g_dpi), ui_dip(20, g_dpi), g_fSmall, 0, 0);

                int delW = ui_dip(68, g_dpi);
                int delX = rcCard.right - ui_dip(10, g_dpi) - delW;
                sc->hDeleteBtn = CreateWindowExW(0, L"BUTTON", L"Delete",
                                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                                 delX, row1Y, delW, ui_dip(25, g_dpi),
                                                 g_hPageWnd, (HMENU)(UINT_PTR)(IDC_SCHED_DEL_BASE + i), g_hInstance, NULL);
                SendMessageW(sc->hDeleteBtn, WM_SETFONT, (WPARAM)g_fSmall, FALSE);

                /* Row 2: Target Display & Color Effect */
                int row2Y = y + ui_dip(42, g_dpi);
                curX = inX;
                make_label(g_hPageWnd, L"Target:", curX, row2Y + ui_dip(4, g_dpi), ui_dip(46, g_dpi), ui_dip(20, g_dpi), g_fSmall, 0, 0);
                curX += ui_dip(48, g_dpi);

                sc->hTargetCombo = make_combo(g_hPageWnd, curX, row2Y, ui_dip(195, g_dpi), ui_dip(180, g_dpi),
                                              (UINT)(IDC_SCHED_TGT_BASE + i), g_fSmall, WS_VSCROLL);
                SendMessageW(sc->hTargetCombo, CB_ADDSTRING, 0, (LPARAM)L"All Displays");
                int selTgt = (_stricmp(sr->target_monitor_id, "ALL") == 0 || !sr->target_monitor_id[0]) ? 0 : -1;
                sc->target_count = 1;
                for (int m = 0; m < knownCount && sc->target_count < g_sharedTargetCount; m++) {
                    wchar_t label[192];
                    format_monitor_target_label(&known[m], label, 192);
                    SendMessageW(sc->hTargetCombo, CB_ADDSTRING, 0, (LPARAM)label);
                    if (selTgt == -1 && _stricmp(sr->target_monitor_id, known[m].hardware_id) == 0) {
                        selTgt = sc->target_count;
                    }
                    sc->target_count++;
                }
                if (selTgt == -1) {
                    wchar_t unk[160], hwW[128];
                    utf8_to_wide(sr->target_monitor_id, hwW, 128);
                    swprintf(unk, 160, L"Display (%ls)", hwW);
                    settings_copy_str(sc->extra_target_id, sizeof(sc->extra_target_id), sr->target_monitor_id);
                    SendMessageW(sc->hTargetCombo, CB_ADDSTRING, 0, (LPARAM)unk);
                    selTgt = sc->target_count;
                    sc->target_count++;
                }
                SendMessageW(sc->hTargetCombo, CB_SETCURSEL, (WPARAM)selTgt, 0);
                curX += ui_dip(208, g_dpi);

                make_label(g_hPageWnd, L"Effect:", curX, row2Y + ui_dip(4, g_dpi), ui_dip(44, g_dpi), ui_dip(20, g_dpi), g_fSmall, 0, 0);
                curX += ui_dip(46, g_dpi);

                int fxW = rcCard.right - ui_dip(10, g_dpi) - curX;
                if (fxW < ui_dip(140, g_dpi)) fxW = ui_dip(140, g_dpi);
                sc->hEffectCombo = make_combo(g_hPageWnd, curX, row2Y, fxW, ui_dip(200, g_dpi),
                                              (UINT)(IDC_SCHED_FX_BASE + i), g_fSmall, WS_VSCROLL);
                sc->effect_count = 0;
                int fxSel = 0;

                sc->effect_actions[sc->effect_count] = SCHED_EFFECT_NONE;
                sc->effect_names[sc->effect_count][0] = '\0';
                sc->effect_count++;
                SendMessageW(sc->hEffectCombo, CB_ADDSTRING, 0, (LPARAM)L"No Change");

                sc->effect_actions[sc->effect_count] = SCHED_EFFECT_OFF;
                sc->effect_names[sc->effect_count][0] = '\0';
                sc->effect_count++;
                SendMessageW(sc->hEffectCombo, CB_ADDSTRING, 0, (LPARAM)L"Turn Off Color Effect");
                if (sr->effect_action == SCHED_EFFECT_OFF) fxSel = 1;

                int bcount = mag_get_builtin_count();
                for (int b = 0; b < bcount && sc->effect_count < MAX_SCHED_FX_ITEMS; b++) {
                    const char *bn = mag_get_builtin_name(b);
                    if (!bn || _stricmp(bn, "Identity") == 0) continue;
                    wchar_t bw[64];
                    utf8_to_wide(bn, bw, 64);
                    SendMessageW(sc->hEffectCombo, CB_ADDSTRING, 0, (LPARAM)bw);
                    sc->effect_actions[sc->effect_count] = SCHED_EFFECT_SET;
                    settings_copy_str(sc->effect_names[sc->effect_count], 64, bn);
                    if (sr->effect_action == SCHED_EFFECT_SET && _stricmp(sr->effect_name, bn) == 0) {
                        fxSel = sc->effect_count;
                    }
                    sc->effect_count++;
                }
                for (int c = 0; c < ps->custom_matrix_count && c < MAX_CUSTOM_MATRICES && sc->effect_count < MAX_SCHED_FX_ITEMS; c++) {
                    wchar_t cw[64], itemW[88];
                    utf8_to_wide(ps->custom_matrices[c].name, cw, 64);
                    swprintf(itemW, 88, L"[Custom] %ls", cw);
                    SendMessageW(sc->hEffectCombo, CB_ADDSTRING, 0, (LPARAM)itemW);
                    sc->effect_actions[sc->effect_count] = SCHED_EFFECT_SET;
                    settings_copy_str(sc->effect_names[sc->effect_count], 64, ps->custom_matrices[c].name);
                    if (sr->effect_action == SCHED_EFFECT_SET && _stricmp(sr->effect_name, ps->custom_matrices[c].name) == 0) {
                        fxSel = sc->effect_count;
                    }
                    sc->effect_count++;
                }
                SendMessageW(sc->hEffectCombo, CB_SETCURSEL, (WPARAM)fxSel, 0);

                y += cardH + ui_dip(10, g_dpi);
            }
        }
    }

    HWND hAddSched = CreateWindowExW(0, L"BUTTON", L"+ Add Schedule",
                                     WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                     padX, y + ui_dip(4, g_dpi), ui_dip(136, g_dpi), ui_dip(32, g_dpi),
                                     g_hPageWnd, (HMENU)IDC_SCHED_ADD, g_hInstance, NULL);
    SendMessageW(hAddSched, WM_SETFONT, (WPARAM)g_fBold, FALSE);
    y += ui_dip(52, g_dpi);

    free(known);
    free(ps);
    g_contentHeight = y + g_scrollY;
}

static void format_last_check_text(const char *iso, wchar_t *out, size_t max_chars) {
    SYSTEMTIME st_local;
    if (strncmp(iso, "0001-", 5) == 0 || !settings_parse_iso_to_systemtime_local(iso, &st_local)) {
        wcsncpy(out, L"Last checked: Never", max_chars - 1);
        out[max_chars - 1] = L'\0';
        return;
    }
    wchar_t dBuf[64] = L"", tBuf[64] = L"";
    GetDateFormatW(LOCALE_USER_DEFAULT, DATE_SHORTDATE, &st_local, NULL, dBuf, 64);
    GetTimeFormatW(LOCALE_USER_DEFAULT, TIME_NOSECONDS, &st_local, NULL, tBuf, 64);
    swprintf(out, max_chars, L"Last checked: %ls %ls", dBuf, tBuf);
}

typedef BOOL (WINAPI *pfnGetFileNameW)(LPOPENFILENAMEW);

static bool run_file_dialog(HWND owner, bool is_save, wchar_t *io_path, size_t max_chars) {
    HMODULE hComDlg = LoadLibraryW(L"comdlg32.dll");
    if (!hComDlg) return false;

    FARPROC p = GetProcAddress(hComDlg, is_save ? "GetSaveFileNameW" : "GetOpenFileNameW");
    pfnGetFileNameW fn = NULL;
    memcpy(&fn, &p, sizeof(fn));

    bool ok = false;
    if (fn) {
        OPENFILENAMEW ofn;
        memset(&ofn, 0, sizeof(ofn));
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = owner;
        ofn.lpstrFilter = L"JSON Preferences (*.json)\0*.json\0All Files (*.*)\0*.*\0";
        ofn.lpstrFile = io_path;
        ofn.nMaxFile = (DWORD)max_chars;
        ofn.lpstrDefExt = L"json";
        ofn.lpstrTitle = is_save ? L"Export SmartTaskbar++ Preferences" : L"Import SmartTaskbar++ Preferences";
        ofn.Flags = OFN_NOCHANGEDIR | OFN_EXPLORER |
                    (is_save ? (OFN_PATHMUSTEXIST | OFN_OVERWRITEPROMPT)
                             : (OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST));
        ok = (fn(&ofn) != FALSE);
    }

    FreeLibrary(hComDlg);
    return ok;
}

static void build_updates_backup_page(int pageW) {
    int padX = ui_dip(24, g_dpi);
    int y = ui_dip(18, g_dpi) - g_scrollY;
    int colW = pageW - padX * 2;
    if (colW < ui_dip(480, g_dpi)) colW = ui_dip(480, g_dpi);

    AppSettings *ps = (AppSettings *)malloc(sizeof(AppSettings));
    if (!ps) return;
    settings_lock();
    *ps = *g_settings;
    settings_unlock();

    /* Automatic Updates */
    make_label(g_hPageWnd, L"Automatic Updates", padX, y, colW, ui_dip(26, g_dpi), g_fHeader, 0, 0);
    y += ui_dip(30, g_dpi);

    wchar_t verBuf[64];
#ifdef APP_VER_MAJ
    swprintf(verBuf, 64, L"Current Version: v%d.%d.%d", APP_VER_MAJ, APP_VER_MIN, APP_VER_PAT);
#else
    swprintf(verBuf, 64, L"Current Version: v%ls", APP_VERSION_W);
#endif
    make_label(g_hPageWnd, verBuf, padX, y, colW, ui_dip(24, g_dpi), g_fBold, 0, 0);
    y += ui_dip(30, g_dpi);

    g_hUpdAutoCheck = make_checkbox(g_hPageWnd, L"Check for updates automatically",
                                    padX, y, colW, ui_dip(24, g_dpi), IDC_UPD_AUTO_CHECK, ps->check_for_updates);
    y += ui_dip(28, g_dpi);

    g_hUpdShowNotify = make_checkbox(g_hPageWnd, L"Show update notification",
                                     padX, y, colW, ui_dip(24, g_dpi), IDC_UPD_SHOW_NOTIFY, ps->show_update_notification);
    EnableWindow(g_hUpdShowNotify, ps->check_for_updates ? TRUE : FALSE);
    y += ui_dip(28, g_dpi);

    g_hUpdAutoInstall = make_checkbox(g_hPageWnd, L"Auto-install updates (waits until you're not busy)",
                                      padX, y, colW, ui_dip(24, g_dpi), IDC_UPD_AUTO_INSTALL, ps->auto_install_updates);
    EnableWindow(g_hUpdAutoInstall, ps->check_for_updates ? TRUE : FALSE);
    y += ui_dip(28, g_dpi);

    g_hUpdShowBadge = make_checkbox(g_hPageWnd, L"Show red dot indicator (Updates tab & tray icon)",
                                    padX, y, colW, ui_dip(24, g_dpi), IDC_UPD_SHOW_BADGE, ps->show_update_badge);
    y += ui_dip(28, g_dpi);

    g_hUpdPreCheck = make_checkbox(g_hPageWnd, L"Include beta / pre-release updates",
                                   padX, y, colW, ui_dip(24, g_dpi), IDC_UPD_PRERELEASE, ps->include_prereleases);
    y += ui_dip(32, g_dpi);

    make_label(g_hPageWnd, L"Check Frequency:", padX, y, ui_dip(200, g_dpi), ui_dip(20, g_dpi), g_fRegular, 0, 0);
    y += ui_dip(22, g_dpi);

    g_hUpdFreqCombo = make_combo(g_hPageWnd, padX, y, ui_dip(340, g_dpi), ui_dip(160, g_dpi),
                                 IDC_UPD_FREQ_COMBO, g_fRegular, WS_VSCROLL);
    SendMessageW(g_hUpdFreqCombo, CB_ADDSTRING, 0, (LPARAM)L"Every Hour");
    SendMessageW(g_hUpdFreqCombo, CB_ADDSTRING, 0, (LPARAM)L"Every Day");
    SendMessageW(g_hUpdFreqCombo, CB_ADDSTRING, 0, (LPARAM)L"Every Week");
    SendMessageW(g_hUpdFreqCombo, CB_ADDSTRING, 0, (LPARAM)L"Every Month");
    SendMessageW(g_hUpdFreqCombo, CB_SETCURSEL, (WPARAM)ps->update_frequency, 0);
    EnableWindow(g_hUpdFreqCombo, ps->check_for_updates ? TRUE : FALSE);
    y += ui_dip(42, g_dpi);

    bool checking = updater_is_checking();
    g_hUpdCheckBtn = CreateWindowExW(0, L"BUTTON",
                                     checking ? L"Checking..." : L"Check for Updates Now",
                                     WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                     padX, y, ui_dip(240, g_dpi), ui_dip(34, g_dpi),
                                     g_hPageWnd, (HMENU)IDC_UPD_CHECK_NOW, g_hInstance, NULL);
    SendMessageW(g_hUpdCheckBtn, WM_SETFONT, (WPARAM)g_fBold, FALSE);
    EnableWindow(g_hUpdCheckBtn, checking ? FALSE : TRUE);
    y += ui_dip(42, g_dpi);

    wchar_t lastBuf[128];
    format_last_check_text(ps->last_update_check, lastBuf, 128);
    free(ps);
    g_hUpdLastLabel = make_label(g_hPageWnd, lastBuf, padX, y, colW, ui_dip(22, g_dpi), g_fSmall, IDC_UPD_LAST_LABEL, 0);
    y += ui_dip(36, g_dpi);

    /* Preferences Backup (Import & Export) */
    make_label(g_hPageWnd, L"Preferences Backup (Import & Export)", padX, y, colW, ui_dip(26, g_dpi), g_fHeader, 0, 0);
    y += ui_dip(30, g_dpi);

    make_label(g_hPageWnd,
               L"Export all preferences, custom color matrices, monitor settings, schedules, and hotkeys to JSON, or import a backup.",
               padX, y, colW, ui_dip(36, g_dpi), g_fSmall, 0, 0);
    y += ui_dip(42, g_dpi);

    HWND hExportBtn = CreateWindowExW(0, L"BUTTON", L"Export Preferences...",
                                      WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                      padX, y, ui_dip(190, g_dpi), ui_dip(34, g_dpi),
                                      g_hPageWnd, (HMENU)IDC_IMP_EXPORT_BTN, g_hInstance, NULL);
    SendMessageW(hExportBtn, WM_SETFONT, (WPARAM)g_fBold, FALSE);

    HWND hImportBtn = CreateWindowExW(0, L"BUTTON", L"Import Preferences...",
                                      WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                      padX + ui_dip(206, g_dpi), y, ui_dip(190, g_dpi), ui_dip(34, g_dpi),
                                      g_hPageWnd, (HMENU)IDC_IMP_IMPORT_BTN, g_hInstance, NULL);
    SendMessageW(hImportBtn, WM_SETFONT, (WPARAM)g_fBold, FALSE);
    y += ui_dip(44, g_dpi);

    g_hImpStatusLabel = make_label(g_hPageWnd, g_impStatusText, padX, y, colW, ui_dip(34, g_dpi),
                                   g_fSmall, IDC_IMP_STATUS, 0);
    y += ui_dip(44, g_dpi);

    /* Configuration File & Reset */
    make_label(g_hPageWnd, L"Configuration File & Reset", padX, y, colW, ui_dip(26, g_dpi), g_fHeader, 0, 0);
    y += ui_dip(30, g_dpi);

    make_label(g_hPageWnd, L"Active settings file:", padX, y, colW, ui_dip(20, g_dpi), g_fRegular, 0, 0);
    y += ui_dip(22, g_dpi);

    wchar_t cfgPath[MAX_PATH] = L"";
    settings_get_path(cfgPath, MAX_PATH);
    HWND hPathEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", cfgPath,
                                     WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_READONLY | ES_AUTOHSCROLL,
                                     padX, y, colW, ui_dip(25, g_dpi),
                                     g_hPageWnd, (HMENU)IDC_IMP_PATH_EDIT, g_hInstance, NULL);
    SendMessageW(hPathEdit, WM_SETFONT, (WPARAM)g_fSmall, FALSE);
    ui_disable_wheel_scroll(hPathEdit, false);
    y += ui_dip(38, g_dpi);

    HWND hOpenDirBtn = CreateWindowExW(0, L"BUTTON", L"Open Settings Folder",
                                       WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                       padX, y, ui_dip(190, g_dpi), ui_dip(32, g_dpi),
                                       g_hPageWnd, (HMENU)IDC_IMP_OPEN_DIR, g_hInstance, NULL);
    SendMessageW(hOpenDirBtn, WM_SETFONT, (WPARAM)g_fRegular, FALSE);

    HWND hResetBtn = CreateWindowExW(0, L"BUTTON", L"Reset All to Defaults",
                                     WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                     padX + ui_dip(206, g_dpi), y, ui_dip(190, g_dpi), ui_dip(32, g_dpi),
                                     g_hPageWnd, (HMENU)IDC_IMP_RESET_BTN, g_hInstance, NULL);
    SendMessageW(hResetBtn, WM_SETFONT, (WPARAM)g_fRegular, FALSE);
    y += ui_dip(48, g_dpi);

    g_contentHeight = y + g_scrollY;
}

static int ui_local_tz_offset_min(void) {
    TIME_ZONE_INFORMATION tzi;
    DWORD id = GetTimeZoneInformation(&tzi);
    long bias = tzi.Bias;
    if (id == TIME_ZONE_ID_DAYLIGHT) bias += tzi.DaylightBias;
    else if (id == TIME_ZONE_ID_STANDARD) bias += tzi.StandardBias;
    return (int)(-bias);
}

static void update_solar_times_label(double lat, double lon) {
    if (!g_hSolTimesLabel || !IsWindow(g_hSolTimesLabel)) return;
    SYSTEMTIME st;
    GetLocalTime(&st);
    int sr = 0, ss = 0;
    wchar_t buf[160];
    if (solar_calc_sunrise_sunset((int)st.wYear, (int)st.wMonth, (int)st.wDay,
                                  lat, lon, ui_local_tz_offset_min(), &sr, &ss)) {
        swprintf(buf, 160, L"Today: Sunrise %02d:%02d   \x2022   Sunset %02d:%02d   (Local Time)",
                 sr / 60, sr % 60, ss / 60, ss % 60);
    } else {
        wcscpy(buf, L"Today: Polar day/night (no sunrise or sunset at this latitude).");
    }
    SetWindowTextW(g_hSolTimesLabel, buf);
}

static void sync_solar_ui_enabled(bool enabled, bool ctrl_bri, bool ctrl_k) {
    BOOL en = enabled ? TRUE : FALSE;
    if (g_hSolLatEdit && IsWindow(g_hSolLatEdit)) EnableWindow(g_hSolLatEdit, en);
    if (g_hSolLonEdit && IsWindow(g_hSolLonEdit)) EnableWindow(g_hSolLonEdit, en);
    if (g_hSolDetectBtn && IsWindow(g_hSolDetectBtn)) EnableWindow(g_hSolDetectBtn, (en && InterlockedCompareExchange(&g_solDetecting, 0, 0) == 0) ? TRUE : FALSE);
    if (g_hSolCtrlBriCheck && IsWindow(g_hSolCtrlBriCheck)) EnableWindow(g_hSolCtrlBriCheck, en);
    if (g_hSolDayBriSlider && IsWindow(g_hSolDayBriSlider)) EnableWindow(g_hSolDayBriSlider, (en && ctrl_bri) ? TRUE : FALSE);
    if (g_hSolNightBriSlider && IsWindow(g_hSolNightBriSlider)) EnableWindow(g_hSolNightBriSlider, (en && ctrl_bri) ? TRUE : FALSE);
    if (g_hSolCtrlKCheck && IsWindow(g_hSolCtrlKCheck)) EnableWindow(g_hSolCtrlKCheck, en);
    if (g_hSolDayKSlider && IsWindow(g_hSolDayKSlider)) EnableWindow(g_hSolDayKSlider, (en && ctrl_k) ? TRUE : FALSE);
    if (g_hSolNightKSlider && IsWindow(g_hSolNightKSlider)) EnableWindow(g_hSolNightKSlider, (en && ctrl_k) ? TRUE : FALSE);
    if (g_hSolTransEdit && IsWindow(g_hSolTransEdit)) EnableWindow(g_hSolTransEdit, en);
    if (g_hSolTransUd && IsWindow(g_hSolTransUd)) EnableWindow(g_hSolTransUd, en);
}

typedef HINTERNET (WINAPI *pfnSolWinHttpOpen)(LPCWSTR, DWORD, LPCWSTR, LPCWSTR, DWORD);
typedef BOOL      (WINAPI *pfnSolWinHttpSetTimeouts)(HINTERNET, int, int, int, int);
typedef HINTERNET (WINAPI *pfnSolWinHttpConnect)(HINTERNET, LPCWSTR, INTERNET_PORT, DWORD);
typedef HINTERNET (WINAPI *pfnSolWinHttpOpenRequest)(HINTERNET, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR *, DWORD);
typedef BOOL      (WINAPI *pfnSolWinHttpSendRequest)(HINTERNET, LPCWSTR, DWORD, LPVOID, DWORD, DWORD, DWORD_PTR);
typedef BOOL      (WINAPI *pfnSolWinHttpReceiveResponse)(HINTERNET, LPVOID);
typedef BOOL      (WINAPI *pfnSolWinHttpQueryDataAvailable)(HINTERNET, LPDWORD);
typedef BOOL      (WINAPI *pfnSolWinHttpReadData)(HINTERNET, LPVOID, DWORD, LPDWORD);
typedef BOOL      (WINAPI *pfnSolWinHttpCloseHandle)(HINTERNET);

static DWORD WINAPI detect_location_thread(LPVOID lpParam) {
    (void)lpParam;
    double det_lat = 0.0, det_lon = 0.0;
    bool ok = false;

    HMODULE hHttp = LoadLibraryW(L"winhttp.dll");
    if (hHttp) {
        pfnSolWinHttpOpen fnOpen = (pfnSolWinHttpOpen)(void *)GetProcAddress(hHttp, "WinHttpOpen");
        pfnSolWinHttpSetTimeouts fnTo = (pfnSolWinHttpSetTimeouts)(void *)GetProcAddress(hHttp, "WinHttpSetTimeouts");
        pfnSolWinHttpConnect fnConn = (pfnSolWinHttpConnect)(void *)GetProcAddress(hHttp, "WinHttpConnect");
        pfnSolWinHttpOpenRequest fnReq = (pfnSolWinHttpOpenRequest)(void *)GetProcAddress(hHttp, "WinHttpOpenRequest");
        pfnSolWinHttpSendRequest fnSend = (pfnSolWinHttpSendRequest)(void *)GetProcAddress(hHttp, "WinHttpSendRequest");
        pfnSolWinHttpReceiveResponse fnRecv = (pfnSolWinHttpReceiveResponse)(void *)GetProcAddress(hHttp, "WinHttpReceiveResponse");
        pfnSolWinHttpQueryDataAvailable fnAvail = (pfnSolWinHttpQueryDataAvailable)(void *)GetProcAddress(hHttp, "WinHttpQueryDataAvailable");
        pfnSolWinHttpReadData fnRead = (pfnSolWinHttpReadData)(void *)GetProcAddress(hHttp, "WinHttpReadData");
        pfnSolWinHttpCloseHandle fnClose = (pfnSolWinHttpCloseHandle)(void *)GetProcAddress(hHttp, "WinHttpCloseHandle");

        if (fnOpen && fnTo && fnConn && fnReq && fnSend && fnRecv && fnAvail && fnRead && fnClose) {
            HINTERNET hSes = fnOpen(L"SmartTaskbar-App", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, NULL, NULL, 0);
            if (hSes) {
                fnTo(hSes, 3000, 3000, 3000, 4000);
                HINTERNET hCon = fnConn(hSes, L"ip-api.com", INTERNET_DEFAULT_HTTP_PORT, 0);
                if (hCon) {
                    HINTERNET hR = fnReq(hCon, L"GET", L"/json/?fields=lat,lon", NULL, NULL, NULL, 0);
                    if (hR) {
                        if (fnSend(hR, NULL, 0, NULL, 0, 0, 0) && fnRecv(hR, NULL)) {
                            char buf[1024];
                            size_t total = 0;
                            DWORD avail = 0;
                            while (total < sizeof(buf) - 1 && fnAvail(hR, &avail) && avail > 0) {
                                DWORD want = (avail < (DWORD)(sizeof(buf) - 1 - total)) ? avail : (DWORD)(sizeof(buf) - 1 - total);
                                DWORD rd = 0;
                                if (!fnRead(hR, buf + total, want, &rd) || rd == 0) break;
                                total += rd;
                            }
                            buf[total] = '\0';
                            if (total > 0) {
                                JsonValue *root = json_parse(buf);
                                if (root && root->type == JSON_OBJECT) {
                                    JsonValue *vlat = json_object_get(root, "lat");
                                    JsonValue *vlon = json_object_get(root, "lon");
                                    if (vlat && vlat->type == JSON_NUMBER && vlon && vlon->type == JSON_NUMBER &&
                                        isfinite(vlat->u.num_val) && isfinite(vlon->u.num_val)) {
                                        det_lat = vlat->u.num_val;
                                        det_lon = vlon->u.num_val;
                                        ok = (det_lat >= -90.0 && det_lat <= 90.0 && det_lon >= -180.0 && det_lon <= 180.0);
                                    }
                                }
                                json_free(root);
                            }
                        }
                        fnClose(hR);
                    }
                    fnClose(hCon);
                }
                fnClose(hSes);
            }
        }
        FreeLibrary(hHttp);
    }

    if (ok && g_settings) {
        settings_lock();
        g_settings->solar_latitude = det_lat;
        g_settings->solar_longitude = det_lon;
        settings_unlock();
        settings_save_locked_snapshot();
        if (g_hDaemonWnd && IsWindow(g_hDaemonWnd)) {
            PostMessageW(g_hDaemonWnd, WM_APP_APPLY_COLOR_EFFECT, 1, 1);
        }
    }

    InterlockedExchange(&g_solDetecting, 0);
    if (g_hSettingsWnd && IsWindow(g_hSettingsWnd) && g_activeTab == 5) {
        PostMessageW(g_hSettingsWnd, WM_APP_UI_REBUILD_TAB, 0, 0);
    }
    return 0;
}

static void save_pending_solar_settings(bool normalize_ui) {
    g_dirtySolar = false;
    if (!g_settings) return;
    bool changed = false;

    double lat = 37.7749, lon = -122.4194;
    int tmin = 30;
    settings_lock();
    lat = g_settings->solar_latitude;
    lon = g_settings->solar_longitude;
    tmin = g_settings->solar_transition_min;
    settings_unlock();

    if (g_hSolLatEdit && IsWindow(g_hSolLatEdit)) {
        wchar_t buf[32] = L"";
        GetWindowTextW(g_hSolLatEdit, buf, 32);
        if (buf[0]) {
            wchar_t *end = NULL;
            double v = wcstod(buf, &end);
            if (end != buf && isfinite(v) && v >= -90.0 && v <= 90.0) {
                if (fabs(v - lat) > 0.0001) { lat = v; changed = true; }
            }
        }
        if (normalize_ui) {
            wchar_t nb[32];
            swprintf(nb, 32, L"%.4f", lat);
            bool prev = g_suppressEvents;
            g_suppressEvents = true;
            SetWindowTextW(g_hSolLatEdit, nb);
            g_suppressEvents = prev;
        }
    }
    if (g_hSolLonEdit && IsWindow(g_hSolLonEdit)) {
        wchar_t buf[32] = L"";
        GetWindowTextW(g_hSolLonEdit, buf, 32);
        if (buf[0]) {
            wchar_t *end = NULL;
            double v = wcstod(buf, &end);
            if (end != buf && isfinite(v) && v >= -180.0 && v <= 180.0) {
                if (fabs(v - lon) > 0.0001) { lon = v; changed = true; }
            }
        }
        if (normalize_ui) {
            wchar_t nb[32];
            swprintf(nb, 32, L"%.4f", lon);
            bool prev = g_suppressEvents;
            g_suppressEvents = true;
            SetWindowTextW(g_hSolLonEdit, nb);
            g_suppressEvents = prev;
        }
    }
    if (g_hSolTransEdit && IsWindow(g_hSolTransEdit)) {
        wchar_t buf[16] = L"";
        GetWindowTextW(g_hSolTransEdit, buf, 16);
        if (buf[0]) {
            int v = _wtoi(buf);
            if (v < 0) v = 0;
            if (v > 180) v = 180;
            if (v != tmin) { tmin = v; changed = true; }
        }
        if (normalize_ui) {
            wchar_t nb[16];
            swprintf(nb, 16, L"%d", tmin);
            bool prev = g_suppressEvents;
            g_suppressEvents = true;
            SetWindowTextW(g_hSolTransEdit, nb);
            g_suppressEvents = prev;
        }
    }

    if (changed) {
        settings_lock();
        g_settings->solar_latitude = lat;
        g_settings->solar_longitude = lon;
        g_settings->solar_transition_min = tmin;
        settings_unlock();
        settings_save_locked_snapshot();
        update_solar_times_label(lat, lon);
        if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_APPLY_COLOR_EFFECT, 1, 1);
    }
}

static void build_location_page(int pageW) {
    int padX = ui_dip(24, g_dpi);
    int y = ui_dip(18, g_dpi) - g_scrollY;
    int colW = pageW - padX * 2;
    if (colW < ui_dip(520, g_dpi)) colW = ui_dip(520, g_dpi);

    AppSettings *ps = (AppSettings *)malloc(sizeof(AppSettings));
    if (!ps) return;
    settings_lock();
    *ps = *g_settings;
    settings_unlock();

    make_label(g_hPageWnd, L"Solar (Sunrise & Sunset)", padX, y, colW, ui_dip(26, g_dpi), g_fHeader, 0, 0);
    y += ui_dip(30, g_dpi);

    g_hSolEnableCheck = make_checkbox(g_hPageWnd, L"Enable solar brightness & color temperature",
                                      padX, y, colW, ui_dip(24, g_dpi), IDC_SOL_ENABLE, ps->solar_enabled);
    y += ui_dip(26, g_dpi);

    make_label(g_hPageWnd,
               L"Calculates local sunrise and sunset completely offline using the NOAA solar equation. Zero background network usage.",
               padX, y, colW, ui_dip(22, g_dpi), g_fSmall, 0, 0);
    y += ui_dip(28, g_dpi);

    make_label(g_hPageWnd, L"Latitude:", padX, y + ui_dip(4, g_dpi), ui_dip(62, g_dpi), ui_dip(20, g_dpi), g_fRegular, 0, 0);
    wchar_t latBuf[32], lonBuf[32];
    swprintf(latBuf, 32, L"%.4f", ps->solar_latitude);
    swprintf(lonBuf, 32, L"%.4f", ps->solar_longitude);
    g_hSolLatEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", latBuf,
                                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | ES_CENTER,
                                    padX + ui_dip(64, g_dpi), y, ui_dip(92, g_dpi), ui_dip(25, g_dpi),
                                    g_hPageWnd, (HMENU)IDC_SOL_LAT_EDIT, g_hInstance, NULL);
    SendMessageW(g_hSolLatEdit, WM_SETFONT, (WPARAM)g_fRegular, FALSE);
    ui_disable_wheel_scroll(g_hSolLatEdit, false);

    make_label(g_hPageWnd, L"Longitude:", padX + ui_dip(174, g_dpi), y + ui_dip(4, g_dpi), ui_dip(74, g_dpi), ui_dip(20, g_dpi), g_fRegular, 0, 0);
    g_hSolLonEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", lonBuf,
                                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | ES_CENTER,
                                    padX + ui_dip(250, g_dpi), y, ui_dip(92, g_dpi), ui_dip(25, g_dpi),
                                    g_hPageWnd, (HMENU)IDC_SOL_LON_EDIT, g_hInstance, NULL);
    SendMessageW(g_hSolLonEdit, WM_SETFONT, (WPARAM)g_fRegular, FALSE);
    ui_disable_wheel_scroll(g_hSolLonEdit, false);

    bool busy = (InterlockedCompareExchange(&g_solDetecting, 0, 0) != 0);
    g_hSolDetectBtn = CreateWindowExW(0, L"BUTTON", busy ? L"Detecting..." : L"Detect via IP",
                                      WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                      padX + ui_dip(360, g_dpi), y - ui_dip(1, g_dpi), ui_dip(126, g_dpi), ui_dip(27, g_dpi),
                                      g_hPageWnd, (HMENU)IDC_SOL_DETECT_BTN, g_hInstance, NULL);
    SendMessageW(g_hSolDetectBtn, WM_SETFONT, (WPARAM)g_fRegular, FALSE);
    y += ui_dip(36, g_dpi);

    g_hSolTimesLabel = make_label(g_hPageWnd, L"", padX, y, colW, ui_dip(22, g_dpi), g_fBold, IDC_SOL_TIMES_LABEL, 0);
    update_solar_times_label(ps->solar_latitude, ps->solar_longitude);
    y += ui_dip(34, g_dpi);

    /* Brightness targets */
    g_hSolCtrlBriCheck = make_checkbox(g_hPageWnd, L"Adjust display brightness automatically",
                                       padX, y, colW, ui_dip(24, g_dpi), IDC_SOL_CTRL_BRI, ps->solar_control_brightness);
    y += ui_dip(28, g_dpi);

    make_label(g_hPageWnd, L"Day Brightness:", padX + ui_dip(18, g_dpi), y + ui_dip(4, g_dpi), ui_dip(116, g_dpi), ui_dip(20, g_dpi), g_fRegular, 0, 0);
    g_hSolDayBriSlider = CreateWindowExW(0, TRACKBAR_CLASSW, L"",
                                         WS_CHILD | WS_VISIBLE | WS_TABSTOP | TBS_HORZ | TBS_NOTICKS,
                                         padX + ui_dip(138, g_dpi), y, ui_dip(210, g_dpi), ui_dip(28, g_dpi),
                                         g_hPageWnd, (HMENU)IDC_SOL_DAY_BRI_SLIDER, g_hInstance, NULL);
    SendMessageW(g_hSolDayBriSlider, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
    SendMessageW(g_hSolDayBriSlider, TBM_SETPOS, TRUE, ps->solar_day_brightness);
    ui_attach_jump_slider(g_hSolDayBriSlider);
    wchar_t vbuf[24];
    swprintf(vbuf, 24, L"%d%%", ps->solar_day_brightness);
    g_hSolDayBriLabel = make_label(g_hPageWnd, vbuf, padX + ui_dip(356, g_dpi), y + ui_dip(4, g_dpi), ui_dip(52, g_dpi), ui_dip(20, g_dpi), g_fBold, IDC_SOL_DAY_BRI_LABEL, 0);
    y += ui_dip(32, g_dpi);

    make_label(g_hPageWnd, L"Night Brightness:", padX + ui_dip(18, g_dpi), y + ui_dip(4, g_dpi), ui_dip(116, g_dpi), ui_dip(20, g_dpi), g_fRegular, 0, 0);
    g_hSolNightBriSlider = CreateWindowExW(0, TRACKBAR_CLASSW, L"",
                                           WS_CHILD | WS_VISIBLE | WS_TABSTOP | TBS_HORZ | TBS_NOTICKS,
                                           padX + ui_dip(138, g_dpi), y, ui_dip(210, g_dpi), ui_dip(28, g_dpi),
                                           g_hPageWnd, (HMENU)IDC_SOL_NIGHT_BRI_SLIDER, g_hInstance, NULL);
    SendMessageW(g_hSolNightBriSlider, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
    SendMessageW(g_hSolNightBriSlider, TBM_SETPOS, TRUE, ps->solar_night_brightness);
    ui_attach_jump_slider(g_hSolNightBriSlider);
    swprintf(vbuf, 24, L"%d%%", ps->solar_night_brightness);
    g_hSolNightBriLabel = make_label(g_hPageWnd, vbuf, padX + ui_dip(356, g_dpi), y + ui_dip(4, g_dpi), ui_dip(52, g_dpi), ui_dip(20, g_dpi), g_fBold, IDC_SOL_NIGHT_BRI_LABEL, 0);
    y += ui_dip(38, g_dpi);

    /* Color temp targets */
    g_hSolCtrlKCheck = make_checkbox(g_hPageWnd, L"Adjust color temperature (Kelvin) automatically",
                                     padX, y, colW, ui_dip(24, g_dpi), IDC_SOL_CTRL_K, ps->solar_control_kelvin);
    y += ui_dip(28, g_dpi);

    make_label(g_hPageWnd, L"Day Temp:", padX + ui_dip(18, g_dpi), y + ui_dip(4, g_dpi), ui_dip(116, g_dpi), ui_dip(20, g_dpi), g_fRegular, 0, 0);
    g_hSolDayKSlider = CreateWindowExW(0, TRACKBAR_CLASSW, L"",
                                       WS_CHILD | WS_VISIBLE | WS_TABSTOP | TBS_HORZ | TBS_NOTICKS,
                                       padX + ui_dip(138, g_dpi), y, ui_dip(210, g_dpi), ui_dip(28, g_dpi),
                                       g_hPageWnd, (HMENU)IDC_SOL_DAY_K_SLIDER, g_hInstance, NULL);
    SendMessageW(g_hSolDayKSlider, TBM_SETRANGE, TRUE, MAKELPARAM(1900, 6500));
    SendMessageW(g_hSolDayKSlider, TBM_SETPOS, TRUE, ps->solar_day_kelvin);
    SendMessageW(g_hSolDayKSlider, TBM_SETPAGESIZE, 0, 200);
    ui_attach_jump_slider(g_hSolDayKSlider);
    swprintf(vbuf, 24, L"%dK", ps->solar_day_kelvin);
    g_hSolDayKLabel = make_label(g_hPageWnd, vbuf, padX + ui_dip(356, g_dpi), y + ui_dip(4, g_dpi), ui_dip(64, g_dpi), ui_dip(20, g_dpi), g_fBold, IDC_SOL_DAY_K_LABEL, 0);
    y += ui_dip(32, g_dpi);

    make_label(g_hPageWnd, L"Night Temp:", padX + ui_dip(18, g_dpi), y + ui_dip(4, g_dpi), ui_dip(116, g_dpi), ui_dip(20, g_dpi), g_fRegular, 0, 0);
    g_hSolNightKSlider = CreateWindowExW(0, TRACKBAR_CLASSW, L"",
                                         WS_CHILD | WS_VISIBLE | WS_TABSTOP | TBS_HORZ | TBS_NOTICKS,
                                         padX + ui_dip(138, g_dpi), y, ui_dip(210, g_dpi), ui_dip(28, g_dpi),
                                         g_hPageWnd, (HMENU)IDC_SOL_NIGHT_K_SLIDER, g_hInstance, NULL);
    SendMessageW(g_hSolNightKSlider, TBM_SETRANGE, TRUE, MAKELPARAM(1900, 6500));
    SendMessageW(g_hSolNightKSlider, TBM_SETPOS, TRUE, ps->solar_night_kelvin);
    SendMessageW(g_hSolNightKSlider, TBM_SETPAGESIZE, 0, 200);
    ui_attach_jump_slider(g_hSolNightKSlider);
    swprintf(vbuf, 24, L"%dK", ps->solar_night_kelvin);
    g_hSolNightKLabel = make_label(g_hPageWnd, vbuf, padX + ui_dip(356, g_dpi), y + ui_dip(4, g_dpi), ui_dip(64, g_dpi), ui_dip(20, g_dpi), g_fBold, IDC_SOL_NIGHT_K_LABEL, 0);
    y += ui_dip(38, g_dpi);

    make_label(g_hPageWnd, L"Transition duration (min):", padX, y + ui_dip(4, g_dpi), ui_dip(172, g_dpi), ui_dip(20, g_dpi), g_fRegular, 0, 0);
    g_hSolTransEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                      WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_NUMBER | ES_RIGHT,
                                      padX + ui_dip(176, g_dpi), y, ui_dip(60, g_dpi), ui_dip(25, g_dpi),
                                      g_hPageWnd, (HMENU)IDC_SOL_TRANS_EDIT, g_hInstance, NULL);
    SendMessageW(g_hSolTransEdit, WM_SETFONT, (WPARAM)g_fRegular, FALSE);
    g_hSolTransUd = CreateWindowExW(0, UPDOWN_CLASSW, L"",
                                    WS_CHILD | WS_VISIBLE | UDS_SETBUDDYINT | UDS_ALIGNRIGHT | UDS_ARROWKEYS | UDS_NOTHOUSANDS,
                                    0, 0, 0, 0,
                                    g_hPageWnd, (HMENU)IDC_SOL_TRANS_UD, g_hInstance, NULL);
    SendMessageW(g_hSolTransUd, UDM_SETBUDDY, (WPARAM)g_hSolTransEdit, 0);
    SendMessageW(g_hSolTransUd, UDM_SETRANGE32, 0, 180);
    SendMessageW(g_hSolTransUd, UDM_SETPOS32, 0, ps->solar_transition_min);
    ui_disable_wheel_scroll(g_hSolTransEdit, false);
    ui_disable_wheel_scroll(g_hSolTransUd, false);
    make_label(g_hPageWnd, L"(0 = instant switch at sunrise/sunset)", padX + ui_dip(246, g_dpi), y + ui_dip(4, g_dpi), ui_dip(280, g_dpi), ui_dip(20, g_dpi), g_fSmall, 0, 0);
    y += ui_dip(44, g_dpi);

    sync_solar_ui_enabled(ps->solar_enabled, ps->solar_control_brightness, ps->solar_control_kelvin);

    /* Independent Solar Time-of-Day Schedules (Color Temperature Only) */
    make_label(g_hPageWnd, L"Color Temperature Schedules (Independent of Brightness)", padX, y, colW, ui_dip(26, g_dpi), g_fHeader, 0, 0);
    y += ui_dip(28, g_dpi);
    make_checkbox(g_hPageWnd, L"Enable color temperature time-of-day schedules",
                  padX, y, colW, ui_dip(24, g_dpi), IDC_SOL_SCHED_ENABLE, ps->solar_schedules_enabled);
    y += ui_dip(30, g_dpi);

    if (ps->solar_schedule_count == 0) {
        make_label(g_hPageWnd, L"No color temperature schedules yet. Click '+ Add Solar Schedule' below.",
                   padX, y, colW, ui_dip(22, g_dpi), g_fSmall, 0, 0);
        y += ui_dip(28, g_dpi);
    } else {
        int sCardW = ui_dip(600, g_dpi);
        if (colW > sCardW) sCardW = colW;
        if (sCardW > pageW - padX * 2) sCardW = pageW - padX * 2;
        int sCardH = ui_dip(40, g_dpi);
        BOOL sEn = ps->solar_schedules_enabled ? TRUE : FALSE;

        for (int i = 0; i < ps->solar_schedule_count && i < MAX_SOLAR_SCHEDULE_RULES; i++) {
            const SolarScheduleRule *sr = &ps->solar_schedules[i];
            if (g_cardRects && g_cardRectCount < MAX_SHORTCUT_RULES + MAX_KNOWN_MONITORS + MAX_SOLAR_SCHEDULE_RULES) {
                RECT rcS;
                rcS.left = padX;
                rcS.top = y;
                rcS.right = padX + sCardW;
                rcS.bottom = y + sCardH;
                g_cardRects[g_cardRectCount].card_rect = rcS;
                g_cardRects[g_cardRectCount].shaded = ((i % 2) == 1);
                g_cardRectCount++;
            }

            int ry = y + ui_dip(8, g_dpi);
            HWND hEn = make_checkbox(g_hPageWnd, L"Enabled", padX + ui_dip(10, g_dpi), ry + ui_dip(1, g_dpi),
                                     ui_dip(76, g_dpi), ui_dip(22, g_dpi), (UINT)(IDC_SOL_SCHED_EN_BASE + i), sr->enabled);
            EnableWindow(hEn, sEn);

            make_label(g_hPageWnd, L"Time:", padX + ui_dip(94, g_dpi), ry + ui_dip(3, g_dpi), ui_dip(40, g_dpi), ui_dip(18, g_dpi), g_fSmall, 0, 0);
            wchar_t hbuf[16], mbuf[16], kstr[16];
            swprintf(hbuf, 16, L"%02d", sr->hour);
            swprintf(mbuf, 16, L"%02d", sr->minute);
            swprintf(kstr, 16, L"%d", sr->kelvin);

            HWND hHr = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", hbuf,
                                       WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_NUMBER | ES_CENTER,
                                       padX + ui_dip(136, g_dpi), ry, ui_dip(38, g_dpi), ui_dip(23, g_dpi),
                                       g_hPageWnd, (HMENU)(UINT_PTR)(IDC_SOL_SCHED_HR_BASE + i), g_hInstance, NULL);
            SendMessageW(hHr, WM_SETFONT, (WPARAM)g_fSmall, FALSE);
            SendMessageW(hHr, EM_LIMITTEXT, 2, 0);
            EnableWindow(hHr, sEn);

            make_label(g_hPageWnd, L":", padX + ui_dip(177, g_dpi), ry + ui_dip(3, g_dpi), ui_dip(8, g_dpi), ui_dip(18, g_dpi), g_fBold, 0, 0);

            HWND hMin = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", mbuf,
                                        WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_NUMBER | ES_CENTER,
                                        padX + ui_dip(186, g_dpi), ry, ui_dip(38, g_dpi), ui_dip(23, g_dpi),
                                        g_hPageWnd, (HMENU)(UINT_PTR)(IDC_SOL_SCHED_MIN_BASE + i), g_hInstance, NULL);
            SendMessageW(hMin, WM_SETFONT, (WPARAM)g_fSmall, FALSE);
            SendMessageW(hMin, EM_LIMITTEXT, 2, 0);
            EnableWindow(hMin, sEn);

            make_label(g_hPageWnd, L"Temp (K):", padX + ui_dip(242, g_dpi), ry + ui_dip(3, g_dpi), ui_dip(64, g_dpi), ui_dip(18, g_dpi), g_fSmall, 0, 0);

            HWND hK = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", kstr,
                                      WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_NUMBER | ES_CENTER,
                                      padX + ui_dip(308, g_dpi), ry, ui_dip(56, g_dpi), ui_dip(23, g_dpi),
                                      g_hPageWnd, (HMENU)(UINT_PTR)(IDC_SOL_SCHED_K_BASE + i), g_hInstance, NULL);
            SendMessageW(hK, WM_SETFONT, (WPARAM)g_fSmall, FALSE);
            SendMessageW(hK, EM_LIMITTEXT, 4, 0);
            EnableWindow(hK, sEn);

            int delW = ui_dip(68, g_dpi);
            HWND hDel = CreateWindowExW(0, L"BUTTON", L"Delete",
                                        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                        padX + sCardW - ui_dip(10, g_dpi) - delW, ry - ui_dip(1, g_dpi), delW, ui_dip(24, g_dpi),
                                        g_hPageWnd, (HMENU)(UINT_PTR)(IDC_SOL_SCHED_DEL_BASE + i), g_hInstance, NULL);
            SendMessageW(hDel, WM_SETFONT, (WPARAM)g_fSmall, FALSE);

            y += sCardH + ui_dip(6, g_dpi);
        }
    }

    HWND hAddSolBtn = CreateWindowExW(0, L"BUTTON", L"+ Add Solar Schedule",
                                      WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                      padX, y + ui_dip(4, g_dpi), ui_dip(170, g_dpi), ui_dip(28, g_dpi),
                                      g_hPageWnd, (HMENU)IDC_SOL_SCHED_ADD, g_hInstance, NULL);
    SendMessageW(hAddSolBtn, WM_SETFONT, (WPARAM)g_fRegular, FALSE);
    y += ui_dip(46, g_dpi);

    free(ps);
    g_contentHeight = y + g_scrollY;
}

static const wchar_t * const g_iconFontChoices[] = {
    L"Segoe UI",
    L"Arial",
    L"Consolas",
    L"Calibri",
    L"Tahoma",
    L"Verdana",
    L"Microsoft Sans Serif"
};
#define ICON_FONT_CHOICE_COUNT 7

typedef struct {
    wchar_t names[64][64];
    int count;
} RunningExeList;

static BOOL CALLBACK enum_running_apps_proc(HWND hwnd, LPARAM lParam) {
    RunningExeList *list = (RunningExeList *)lParam;
    if (!list || list->count >= 64) return FALSE;
    if (!IsWindowVisible(hwnd)) return TRUE;
    if (GetWindowTextLengthW(hwnd) <= 0) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0) return TRUE;
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) return TRUE;
    wchar_t path[MAX_PATH];
    DWORD sz = MAX_PATH;
    if (QueryFullProcessImageNameW(hProc, 0, path, &sz)) {
        const wchar_t *base = wcsrchr(path, L'\\');
        base = base ? (base + 1) : path;
        if (base[0] && wcslen(base) < 63) {
            bool dup = false;
            for (int i = 0; i < list->count; i++) {
                if (_wcsicmp(list->names[i], base) == 0) { dup = true; break; }
            }
            if (!dup) {
                wcsncpy(list->names[list->count], base, 63);
                list->names[list->count][63] = L'\0';
                list->count++;
            }
        }
    }
    CloseHandle(hProc);
    return TRUE;
}

static bool browse_exe_basename(HWND owner, wchar_t *outName, size_t outChars) {
    if (!outName || outChars == 0) return false;
    wchar_t path[MAX_PATH] = L"";
    OPENFILENAMEW ofn;
    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"Applications (*.exe)\0*.exe\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
    if (!GetOpenFileNameW(&ofn)) return false;
    const wchar_t *base = wcsrchr(path, L'\\');
    base = base ? (base + 1) : path;
    if (!base[0]) return false;
    wcsncpy(outName, base, outChars - 1);
    outName[outChars - 1] = L'\0';
    return true;
}

static bool pick_running_app_menu(HWND hAnchor, wchar_t *outName, size_t outChars) {
    if (!hAnchor || !outName || outChars == 0) return false;
    RunningExeList list;
    memset(&list, 0, sizeof(list));
    EnumWindows(enum_running_apps_proc, (LPARAM)&list);
    if (list.count == 0) return false;

    HMENU hMenu = CreatePopupMenu();
    if (!hMenu) return false;
    for (int i = 0; i < list.count; i++) {
        AppendMenuW(hMenu, MF_STRING, (UINT_PTR)(i + 1), list.names[i]);
    }
    RECT rc;
    GetWindowRect(hAnchor, &rc);
    int cmd = (int)TrackPopupMenu(hMenu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN,
                                  rc.left, rc.bottom, 0, g_hSettingsWnd, NULL);
    DestroyMenu(hMenu);
    if (cmd >= 1 && cmd <= list.count) {
        wcsncpy(outName, list.names[cmd - 1], outChars - 1);
        outName[outChars - 1] = L'\0';
        return true;
    }
    return false;
}

static void build_pause_page(int pageW) {
    int padX = ui_dip(24, g_dpi);
    int y = ui_dip(18, g_dpi) - g_scrollY;
    int colW = pageW - padX * 2;
    if (colW < ui_dip(520, g_dpi)) colW = ui_dip(520, g_dpi);

    AppSettings *ps = (AppSettings *)malloc(sizeof(AppSettings));
    if (!ps) return;
    settings_lock();
    *ps = *g_settings;
    settings_unlock();

    make_label(g_hPageWnd, L"Pause List (Auto-Disable for Specific Apps)", padX, y, colW, ui_dip(26, g_dpi), g_fHeader, 0, 0);
    y += ui_dip(28, g_dpi);
    make_label(g_hPageWnd, L"Temporarily disables color effects & temperature when a listed app is focused.",
               padX, y, colW, ui_dip(22, g_dpi), g_fSmall, 0, 0);
    y += ui_dip(26, g_dpi);

    g_hClrPauseList = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", L"",
                                      WS_CHILD | WS_VISIBLE | WS_TABSTOP | LBS_NOTIFY | WS_VSCROLL | LBS_NOINTEGRALHEIGHT,
                                      padX, y, ui_dip(300, g_dpi), ui_dip(120, g_dpi),
                                      g_hPageWnd, (HMENU)IDC_CLR_PAUSE_LIST, g_hInstance, NULL);
    SendMessageW(g_hClrPauseList, WM_SETFONT, (WPARAM)g_fRegular, FALSE);
    for (int i = 0; i < ps->pause_app_count && i < MAX_PAUSE_APPS; i++) {
        wchar_t pw[64];
        utf8_to_wide(ps->pause_apps[i], pw, 64);
        SendMessageW(g_hClrPauseList, LB_ADDSTRING, 0, (LPARAM)pw);
    }

    int px = padX + ui_dip(314, g_dpi);
    g_hClrPauseEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                      WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                      px, y, ui_dip(200, g_dpi), ui_dip(26, g_dpi),
                                      g_hPageWnd, (HMENU)IDC_CLR_PAUSE_EDIT, g_hInstance, NULL);
    SendMessageW(g_hClrPauseEdit, WM_SETFONT, (WPARAM)g_fRegular, FALSE);
    SendMessageW(g_hClrPauseEdit, EM_LIMITTEXT, 60, 0);
    SendMessageW(g_hClrPauseEdit, EM_SETCUEBANNER, FALSE, (LPARAM)L"e.g. vlc.exe");
    ui_disable_wheel_scroll(g_hClrPauseEdit, false);

    HWND hPauseAdd = CreateWindowExW(0, L"BUTTON", L"Add",
                                     WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                     px, y + ui_dip(32, g_dpi), ui_dip(94, g_dpi), ui_dip(26, g_dpi),
                                     g_hPageWnd, (HMENU)IDC_CLR_PAUSE_ADD, g_hInstance, NULL);
    SendMessageW(hPauseAdd, WM_SETFONT, (WPARAM)g_fRegular, FALSE);

    HWND hPauseRem = CreateWindowExW(0, L"BUTTON", L"Remove",
                                     WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                     px + ui_dip(104, g_dpi), y + ui_dip(32, g_dpi), ui_dip(96, g_dpi), ui_dip(26, g_dpi),
                                     g_hPageWnd, (HMENU)IDC_CLR_PAUSE_REMOVE, g_hInstance, NULL);
    SendMessageW(hPauseRem, WM_SETFONT, (WPARAM)g_fRegular, FALSE);

    HWND hPauseBrowse = CreateWindowExW(0, L"BUTTON", L"Browse...",
                                        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                        px, y + ui_dip(64, g_dpi), ui_dip(94, g_dpi), ui_dip(26, g_dpi),
                                        g_hPageWnd, (HMENU)IDC_CLR_PAUSE_BROWSE, g_hInstance, NULL);
    SendMessageW(hPauseBrowse, WM_SETFONT, (WPARAM)g_fSmall, FALSE);

    HWND hPausePick = CreateWindowExW(0, L"BUTTON", L"Running...",
                                      WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                      px + ui_dip(104, g_dpi), y + ui_dip(64, g_dpi), ui_dip(96, g_dpi), ui_dip(26, g_dpi),
                                      g_hPageWnd, (HMENU)IDC_CLR_PAUSE_PICK, g_hInstance, NULL);
    SendMessageW(hPausePick, WM_SETFONT, (WPARAM)g_fSmall, FALSE);

    y += ui_dip(142, g_dpi);

    /* Taskbar Window Filter (moved from General tab) */
    make_label(g_hPageWnd, L"Taskbar Window Filter (Auto Mode)", padX, y, colW, ui_dip(26, g_dpi), g_fHeader, 0, 0);
    y += ui_dip(28, g_dpi);
    make_label(g_hPageWnd,
               L"Filter by executable name (e.g. rainmeter.exe) or Win32 class name (e.g. RainmeterMeterWindow).",
               padX, y, colW, ui_dip(20, g_dpi), g_fSmall, 0, 0);
    y += ui_dip(24, g_dpi);

    g_hGenFilterModeCombo = make_combo(g_hPageWnd, padX, y, ui_dip(300, g_dpi), ui_dip(140, g_dpi),
                                       IDC_GEN_FILTER_MODE, g_fRegular, WS_VSCROLL);
    SendMessageW(g_hGenFilterModeCombo, CB_ADDSTRING, 0, (LPARAM)L"Disabled (all windows)");
    SendMessageW(g_hGenFilterModeCombo, CB_ADDSTRING, 0, (LPARAM)L"Blacklist (ignore listed)");
    SendMessageW(g_hGenFilterModeCombo, CB_ADDSTRING, 0, (LPARAM)L"Whitelist (only react to listed)");
    SendMessageW(g_hGenFilterModeCombo, CB_SETCURSEL, (WPARAM)ps->taskbar_filter_mode, 0);
    y += ui_dip(34, g_dpi);

    int fListW = ui_dip(300, g_dpi);
    g_hGenFilterList = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", L"",
                                       WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_TABSTOP | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
                                       padX, y, fListW, ui_dip(120, g_dpi),
                                       g_hPageWnd, (HMENU)IDC_GEN_FILTER_LIST, g_hInstance, NULL);
    SendMessageW(g_hGenFilterList, WM_SETFONT, (WPARAM)g_fRegular, TRUE);
    for (int i = 0; i < ps->taskbar_filter_count && i < MAX_TASKBAR_FILTER_APPS; i++) {
        if (!ps->taskbar_filter_apps[i][0]) continue;
        wchar_t wname[64] = L"";
        utf8_to_wide(ps->taskbar_filter_apps[i], wname, 64);
        SendMessageW(g_hGenFilterList, LB_ADDSTRING, 0, (LPARAM)wname);
    }
    int fCtrlX = padX + fListW + ui_dip(14, g_dpi);
    g_hGenFilterEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                       WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                       fCtrlX, y, ui_dip(200, g_dpi), ui_dip(26, g_dpi),
                                       g_hPageWnd, (HMENU)IDC_GEN_FILTER_EDIT, g_hInstance, NULL);
    SendMessageW(g_hGenFilterEdit, WM_SETFONT, (WPARAM)g_fRegular, TRUE);
    SendMessageW(g_hGenFilterEdit, EM_SETCUEBANNER, FALSE, (LPARAM)L"e.g. rainmeter.exe");
    g_hGenFilterAddBtn = CreateWindowExW(0, L"BUTTON", L"Add",
                                         WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                         fCtrlX, y + ui_dip(32, g_dpi), ui_dip(94, g_dpi), ui_dip(26, g_dpi),
                                         g_hPageWnd, (HMENU)IDC_GEN_FILTER_ADD, g_hInstance, NULL);
    SendMessageW(g_hGenFilterAddBtn, WM_SETFONT, (WPARAM)g_fRegular, TRUE);
    g_hGenFilterRemoveBtn = CreateWindowExW(0, L"BUTTON", L"Remove",
                                            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                            fCtrlX + ui_dip(104, g_dpi), y + ui_dip(32, g_dpi), ui_dip(96, g_dpi), ui_dip(26, g_dpi),
                                            g_hPageWnd, (HMENU)IDC_GEN_FILTER_REMOVE, g_hInstance, NULL);
    SendMessageW(g_hGenFilterRemoveBtn, WM_SETFONT, (WPARAM)g_fRegular, TRUE);
    g_hGenFilterBrowseBtn = CreateWindowExW(0, L"BUTTON", L"Browse...",
                                            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                            fCtrlX, y + ui_dip(64, g_dpi), ui_dip(94, g_dpi), ui_dip(26, g_dpi),
                                            g_hPageWnd, (HMENU)IDC_GEN_FILTER_BROWSE, g_hInstance, NULL);
    SendMessageW(g_hGenFilterBrowseBtn, WM_SETFONT, (WPARAM)g_fSmall, TRUE);
    g_hGenFilterPickBtn = CreateWindowExW(0, L"BUTTON", L"Running...",
                                          WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                          fCtrlX + ui_dip(104, g_dpi), y + ui_dip(64, g_dpi), ui_dip(96, g_dpi), ui_dip(26, g_dpi),
                                          g_hPageWnd, (HMENU)IDC_GEN_FILTER_PICK, g_hInstance, NULL);
    SendMessageW(g_hGenFilterPickBtn, WM_SETFONT, (WPARAM)g_fSmall, TRUE);

    BOOL fEn = (ps->taskbar_filter_mode != 0) ? TRUE : FALSE;
    EnableWindow(g_hGenFilterList, fEn);
    EnableWindow(g_hGenFilterEdit, fEn);
    EnableWindow(g_hGenFilterAddBtn, fEn);
    EnableWindow(g_hGenFilterRemoveBtn, fEn);
    EnableWindow(g_hGenFilterBrowseBtn, fEn);
    EnableWindow(g_hGenFilterPickBtn, fEn);

    y += ui_dip(142, g_dpi);
    free(ps);
    g_contentHeight = y + g_scrollY;
}

static void build_icon_page(int pageW) {
    int padX = ui_dip(24, g_dpi);
    int y = ui_dip(18, g_dpi) - g_scrollY;
    int colW = pageW - padX * 2;
    if (colW < ui_dip(520, g_dpi)) colW = ui_dip(520, g_dpi);

    AppSettings *ps = (AppSettings *)malloc(sizeof(AppSettings));
    if (!ps) return;
    settings_lock();
    *ps = *g_settings;
    settings_unlock();

    make_label(g_hPageWnd, L"Icon Click Behavior", padX, y, colW, ui_dip(26, g_dpi), g_fHeader, 0, 0);
    y += ui_dip(30, g_dpi);

    int gActW = ui_dip(250, g_dpi);
    int gFxX = padX + gActW + ui_dip(10, g_dpi);
    int gFxW = ui_dip(260, g_dpi);
    if (colW < gActW + ui_dip(10, g_dpi) + gFxW) {
        gActW = (colW - ui_dip(10, g_dpi)) / 2;
        gFxX = padX + gActW + ui_dip(10, g_dpi);
        gFxW = colW - gActW - ui_dip(10, g_dpi);
    }

    make_label(g_hPageWnd, L"Left Click:", padX, y, ui_dip(200, g_dpi), ui_dip(20, g_dpi), g_fRegular, 0, 0);
    y += ui_dip(22, g_dpi);
    g_hClickCombo = make_combo(g_hPageWnd, padX, y, gActW, ui_dip(200, g_dpi),
                               IDC_GEN_CLICK_COMBO, g_fRegular, WS_VSCROLL);
    populate_click_combo(g_hClickCombo, ps->click_action);
    if (ps->click_action == CLICK_ACTION_TOGGLE_INVERSION) {
        g_hClickEffectCombo = make_combo(g_hPageWnd, gFxX, y, gFxW, ui_dip(240, g_dpi),
                                         IDC_GEN_CLICK_EFFECT_COMBO, g_fRegular, WS_VSCROLL);
        populate_color_effect_combo(g_hClickEffectCombo, ps, ps->click_effect);
    }
    y += ui_dip(34, g_dpi);

    make_label(g_hPageWnd, L"Right Click:", padX, y, ui_dip(200, g_dpi), ui_dip(20, g_dpi), g_fRegular, 0, 0);
    y += ui_dip(22, g_dpi);
    g_hRightClickCombo = make_combo(g_hPageWnd, padX, y, gActW, ui_dip(200, g_dpi),
                                    IDC_GEN_RIGHT_CLICK_COMBO, g_fRegular, WS_VSCROLL);
    populate_click_combo(g_hRightClickCombo, ps->right_click_action);
    if (ps->right_click_action == CLICK_ACTION_TOGGLE_INVERSION) {
        g_hRightClickEffectCombo = make_combo(g_hPageWnd, gFxX, y, gFxW, ui_dip(240, g_dpi),
                                              IDC_GEN_RIGHT_CLICK_EFFECT_COMBO, g_fRegular, WS_VSCROLL);
        populate_color_effect_combo(g_hRightClickEffectCombo, ps, ps->right_click_effect);
    }
    y += ui_dip(42, g_dpi);

    make_label(g_hPageWnd, L"Tray Icons & Live DDC Metrics", padX, y, colW, ui_dip(26, g_dpi), g_fHeader, 0, 0);
    y += ui_dip(28, g_dpi);
    make_label(g_hPageWnd,
               L"By default, SmartTaskbar++ shows a single basic icon. Add entries to display live metrics for multiple monitors (like ClickMonitorDDC).",
               padX, y, colW, ui_dip(32, g_dpi), g_fSmall, IDC_ICON_MUTED_LABEL, 0);
    y += ui_dip(38, g_dpi);

    if (ps->tray_icon_count == 0) {
        int eCardW = ui_dip(600, g_dpi);
        if (colW > eCardW) eCardW = colW;
        if (eCardW > pageW - padX * 2) eCardW = pageW - padX * 2;
        int eCardH = ui_dip(116, g_dpi);
        int ePad = ui_dip(18, g_dpi);
        if (g_cardRects && g_cardRectCount < MAX_SHORTCUT_RULES + MAX_KNOWN_MONITORS + MAX_SOLAR_SCHEDULE_RULES + MAX_TRAY_ICONS) {
            RECT rcE;
            rcE.left = padX;
            rcE.top = y;
            rcE.right = padX + eCardW;
            rcE.bottom = y + eCardH;
            g_cardRects[g_cardRectCount].card_rect = rcE;
            g_cardRects[g_cardRectCount].shaded = false;
            g_cardRectCount++;
        }
        make_label(g_hPageWnd, L"No custom tray icons yet",
                   padX + ePad, y + ui_dip(16, g_dpi), eCardW - ePad * 2, ui_dip(22, g_dpi), g_fBold, 0, 0);
        make_label(g_hPageWnd,
                   L"Add an icon to monitor brightness, contrast, volume, or color temperature for any display right in your taskbar tray.",
                   padX + ePad, y + ui_dip(40, g_dpi), eCardW - ePad * 2, ui_dip(30, g_dpi), g_fSmall, IDC_ICON_MUTED_LABEL, 0);
        HWND hAddEmpty = CreateWindowExW(0, L"BUTTON", L"+ Add Tray Icon",
                                         WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                         padX + ePad, y + ui_dip(74, g_dpi), ui_dip(150, g_dpi), ui_dip(28, g_dpi),
                                         g_hPageWnd, (HMENU)IDC_ICON_ADD, g_hInstance, NULL);
        SendMessageW(hAddEmpty, WM_SETFONT, (WPARAM)g_fRegular, FALSE);
        y += eCardH + ui_dip(16, g_dpi);
    } else {
        KnownMonitorView known[MAX_KNOWN_MONITORS];
        int knownCount = brightness_get_known_monitors(known, MAX_KNOWN_MONITORS);

        int iCardW = ui_dip(600, g_dpi);
        if (colW > iCardW) iCardW = colW;
        if (iCardW > pageW - padX * 2) iCardW = pageW - padX * 2;
        int iCardH = ui_dip(202, g_dpi);
        int innerPad = ui_dip(12, g_dpi);
        int innerW = iCardW - innerPad * 2;
        int rowGap = ui_dip(8, g_dpi);
        int actW = ui_dip(230, g_dpi);
        int fxW = ui_dip(240, g_dpi);
        if (innerW < actW + rowGap + fxW) {
            actW = (innerW - rowGap) / 2;
            fxW = innerW - actW - rowGap;
        }

        for (int i = 0; i < ps->tray_icon_count && i < MAX_TRAY_ICONS; i++) {
            const TrayIconConfig *ti = &ps->tray_icons[i];
            if (g_cardRects && g_cardRectCount < MAX_SHORTCUT_RULES + MAX_KNOWN_MONITORS + MAX_SOLAR_SCHEDULE_RULES + MAX_TRAY_ICONS) {
                RECT rcI;
                rcI.left = padX;
                rcI.top = y;
                rcI.right = padX + iCardW;
                rcI.bottom = y + iCardH;
                g_cardRects[g_cardRectCount].card_rect = rcI;
                g_cardRects[g_cardRectCount].shaded = ((i % 2) == 1);
                g_cardRectCount++;
            }

            int leftX = padX + innerPad;
            int r1Y = y + ui_dip(10, g_dpi);
            int r2Y = y + ui_dip(42, g_dpi);
            int r3LabelY = y + ui_dip(76, g_dpi);
            int r3Y = y + ui_dip(94, g_dpi);
            int r4LabelY = y + ui_dip(124, g_dpi);
            int r4Y = y + ui_dip(142, g_dpi);
            int r5Y = y + ui_dip(172, g_dpi);

            HWND hMetric = make_combo(g_hPageWnd, leftX, r1Y, ui_dip(150, g_dpi), ui_dip(160, g_dpi),
                                      (UINT)(IDC_ICON_METRIC_BASE + i), g_fSmall, WS_VSCROLL);
            SendMessageW(hMetric, CB_ADDSTRING, 0, (LPARAM)L"Basic Icon");
            SendMessageW(hMetric, CB_ADDSTRING, 0, (LPARAM)L"Brightness %");
            SendMessageW(hMetric, CB_ADDSTRING, 0, (LPARAM)L"Contrast %");
            SendMessageW(hMetric, CB_ADDSTRING, 0, (LPARAM)L"Volume %");
            SendMessageW(hMetric, CB_ADDSTRING, 0, (LPARAM)L"Color Temp (K)");
            SendMessageW(hMetric, CB_SETCURSEL, (WPARAM)ti->metric, 0);

            HWND hMon = make_combo(g_hPageWnd, leftX + ui_dip(158, g_dpi), r1Y, ui_dip(220, g_dpi), ui_dip(180, g_dpi),
                                   (UINT)(IDC_ICON_MON_BASE + i), g_fSmall, WS_VSCROLL);
            SendMessageW(hMon, CB_ADDSTRING, 0, (LPARAM)L"Primary Monitor");
            SendMessageW(hMon, CB_ADDSTRING, 0, (LPARAM)L"All Monitors (avg)");
            int selMon = (_stricmp(ti->target_monitor_id, "ALL") == 0) ? 1 : 0;
            for (int k = 0; k < knownCount; k++) {
                const wchar_t *nm = known[k].display_name[0] ? known[k].display_name : known[k].system_model_name;
                SendMessageW(hMon, CB_ADDSTRING, 0, (LPARAM)nm);
                if (_stricmp(ti->target_monitor_id, known[k].hardware_id) == 0) {
                    selMon = k + 2;
                }
            }
            SendMessageW(hMon, CB_SETCURSEL, (WPARAM)selMon, 0);

            int delW = ui_dip(68, g_dpi);
            HWND hDel = CreateWindowExW(0, L"BUTTON", L"Remove",
                                        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                        padX + iCardW - innerPad - delW, r1Y, delW, ui_dip(24, g_dpi),
                                        g_hPageWnd, (HMENU)(UINT_PTR)(IDC_ICON_DEL_BASE + i), g_hInstance, NULL);
            SendMessageW(hDel, WM_SETFONT, (WPARAM)g_fSmall, FALSE);

            wchar_t colLabel[32];
            swprintf(colLabel, 32, L"#%02X%02X%02X",
                     GetRValue(ti->text_color), GetGValue(ti->text_color), GetBValue(ti->text_color));
            HWND hCol = CreateWindowExW(0, L"BUTTON", colLabel,
                                        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                        leftX, r2Y, ui_dip(116, g_dpi), ui_dip(24, g_dpi),
                                        g_hPageWnd, (HMENU)(UINT_PTR)(IDC_ICON_COLOR_BASE + i), g_hInstance, NULL);
            SendMessageW(hCol, WM_SETFONT, (WPARAM)g_fSmall, FALSE);

            make_label(g_hPageWnd, L"Font:", leftX + ui_dip(128, g_dpi), r2Y + ui_dip(3, g_dpi), ui_dip(36, g_dpi), ui_dip(18, g_dpi), g_fSmall, IDC_ICON_MUTED_LABEL, 0);
            HWND hFont = make_combo(g_hPageWnd, leftX + ui_dip(168, g_dpi), r2Y, ui_dip(170, g_dpi), ui_dip(160, g_dpi),
                                    (UINT)(IDC_ICON_FONT_BASE + i), g_fSmall, WS_VSCROLL);
            int selFont = 0;
            wchar_t curFontW[32] = L"Segoe UI";
            utf8_to_wide(ti->font_name, curFontW, 32);
            for (int f = 0; f < ICON_FONT_CHOICE_COUNT; f++) {
                SendMessageW(hFont, CB_ADDSTRING, 0, (LPARAM)g_iconFontChoices[f]);
                if (_wcsicmp(curFontW, g_iconFontChoices[f]) == 0) selFont = f;
            }
            SendMessageW(hFont, CB_SETCURSEL, (WPARAM)selFont, 0);

            make_label(g_hPageWnd, L"Left Click", leftX, r3LabelY, innerW, ui_dip(16, g_dpi), g_fSmall, IDC_ICON_MUTED_LABEL, 0);
            HWND hLClick = make_combo(g_hPageWnd, leftX, r3Y, actW, ui_dip(180, g_dpi),
                                      (UINT)(IDC_ICON_LCLICK_BASE + i), g_fSmall, WS_VSCROLL);
            populate_icon_click_combo(hLClick, ti->click_action);
            if (ti->click_action == (int)CLICK_ACTION_TOGGLE_INVERSION) {
                HWND hLEff = make_combo(g_hPageWnd, leftX + actW + rowGap, r3Y, fxW, ui_dip(220, g_dpi),
                                        (UINT)(IDC_ICON_LEFFECT_BASE + i), g_fSmall, WS_VSCROLL);
                populate_color_effect_combo(hLEff, ps, ti->click_effect);
            }

            make_label(g_hPageWnd, L"Right Click", leftX, r4LabelY, innerW, ui_dip(16, g_dpi), g_fSmall, IDC_ICON_MUTED_LABEL, 0);
            HWND hRClick = make_combo(g_hPageWnd, leftX, r4Y, actW, ui_dip(180, g_dpi),
                                      (UINT)(IDC_ICON_RCLICK_BASE + i), g_fSmall, WS_VSCROLL);
            populate_icon_click_combo(hRClick, ti->right_click_action);
            if (ti->right_click_action == (int)CLICK_ACTION_TOGGLE_INVERSION) {
                HWND hREff = make_combo(g_hPageWnd, leftX + actW + rowGap, r4Y, fxW, ui_dip(220, g_dpi),
                                        (UINT)(IDC_ICON_REFFECT_BASE + i), g_fSmall, WS_VSCROLL);
                populate_color_effect_combo(hREff, ps, ti->right_click_effect);
            }

            bool isDisplayMetric = (ti->metric == TRAY_METRIC_BRIGHTNESS ||
                                    ti->metric == TRAY_METRIC_CONTRAST ||
                                    ti->metric == TRAY_METRIC_VOLUME);
            HWND hHide = make_checkbox(g_hPageWnd, L"Hide icon when display is hidden",
                                       leftX, r5Y, innerW, ui_dip(22, g_dpi),
                                       (UINT)(IDC_ICON_HIDE_BASE + i), ti->hide_when_display_hidden);
            if (hHide) {
                SendMessageW(hHide, WM_SETFONT, (WPARAM)g_fSmall, FALSE);
                EnableWindow(hHide, isDisplayMetric ? TRUE : FALSE);
            }

            y += iCardH + ui_dip(10, g_dpi);
        }
    }

    if (ps->tray_icon_count > 0) {
        HWND hAddIcon = CreateWindowExW(0, L"BUTTON", L"+ Add Tray Icon",
                                        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                        padX, y + ui_dip(4, g_dpi), ui_dip(150, g_dpi), ui_dip(28, g_dpi),
                                        g_hPageWnd, (HMENU)IDC_ICON_ADD, g_hInstance, NULL);
        SendMessageW(hAddIcon, WM_SETFONT, (WPARAM)g_fRegular, FALSE);
        y += ui_dip(46, g_dpi);
    }

    free(ps);
    g_contentHeight = y + g_scrollY;
}

static void rebuild_current_page(bool reset_scroll) {
    if (!g_hPageWnd || !IsWindow(g_hPageWnd)) return;

    g_suppressEvents = true;
    SendMessageW(g_hPageWnd, WM_SETREDRAW, FALSE, 0);

    if (reset_scroll) g_scrollY = 0;
    destroy_all_page_children();

    RECT rc;
    GetClientRect(g_hPageWnd, &rc);
    int pageW = rc.right - rc.left;

    switch (g_activeTab) {
        case 0: build_general_page(pageW); break;
        case 1: build_color_page(pageW); break;
        case 2: build_pause_page(pageW); break;
        case 3: build_brightness_page(pageW); break;
        case 4: build_schedule_idle_page(pageW); break;
        case 5: build_location_page(pageW); break;
        case 6: build_icon_page(pageW); break;
        case 7: build_updates_backup_page(pageW); break;
        default: build_general_page(pageW); break;
    }

    update_scrollbar();
    /* Update target dropdown labels / card rects already adjusted by g_scrollY if scrolled */
    SendMessageW(g_hPageWnd, WM_SETREDRAW, TRUE, 0);
    RedrawWindow(g_hPageWnd, NULL, NULL, RDW_ERASE | RDW_FRAME | RDW_INVALIDATE | RDW_ALLCHILDREN);
    g_suppressEvents = false;
}

static void flush_pending_threshold(void) {
    if (g_hPageWnd) KillTimer(g_hPageWnd, IDT_THRESHOLD_SAVE);
    g_dirtyThreshold = false;
    if (g_settings && g_hThreshSlider && IsWindow(g_hThreshSlider)) {
        int pos = (int)SendMessageW(g_hThreshSlider, TBM_GETPOS, 0, 0);
        settings_lock();
        bool changed = ((int)g_settings->large_screen_threshold != pos);
        g_settings->large_screen_threshold = (double)pos;
        settings_unlock();
        if (changed) {
            settings_save_locked_snapshot();
            taskbar_engine_invalidate_cache();
        }
    }
}

static void format_size_input_w(double val, wchar_t *out, size_t max_chars) {
    if (!out || max_chars == 0) return;
    if (!isfinite(val) || val <= 0.0) {
        out[0] = L'\0';
        return;
    }
    swprintf(out, max_chars, L"%.1f", val);
    size_t len = wcslen(out);
    if (len >= 2 && out[len - 2] == L'.' && out[len - 1] == L'0') {
        out[len - 2] = L'\0';
    }
}

static bool parse_size_override_input(const wchar_t *txt, bool finalize, double *out_val) {
    if (!out_val) return false;
    *out_val = 0.0;
    if (!txt) return true;

    const wchar_t *p = txt;
    while (*p == L' ' || *p == L'\t') p++;
    if (!*p || _wcsicmp(p, L"auto") == 0) {
        *out_val = 0.0;
        return true;
    }

    wchar_t *end = NULL;
    double val = wcstod(p, &end);
    if (end == p) return false;
    while (*end == L' ' || *end == L'\t' || *end == L'\"') end++;
    if (*end != L'\0') return false;
    if (!isfinite(val) || val < 0.0) return false;
    if (val == 0.0) {
        *out_val = 0.0;
        return true;
    }
    if (val < 1.0 || val > 200.0) {
        if (!finalize) return false;
        if (val < 1.0) val = 1.0;
        if (val > 200.0) val = 200.0;
    }
    *out_val = val;
    return true;
}

static void save_pending_monitor_sizes(bool normalize_ui) {
    g_dirtyMonSize = false;
    if (!g_settings) return;
    bool prevSuppress = g_suppressEvents;
    bool any_changed = false;
    for (int i = 0; i < g_monCtrlCount; i++) {
        if (!g_monCtrls[i].hSizeEdit || !IsWindow(g_monCtrls[i].hSizeEdit)) continue;
        wchar_t buf[32] = L"";
        GetWindowTextW(g_monCtrls[i].hSizeEdit, buf, 32);
        double parsed = 0.0;
        if (parse_size_override_input(buf, normalize_ui, &parsed)) {
            if (brightness_set_custom_diagonal(g_monCtrls[i].hardware_id, parsed)) {
                any_changed = true;
            }
            if (normalize_ui) {
                wchar_t norm[32] = L"";
                format_size_input_w(parsed, norm, 32);
                if (wcscmp(buf, norm) != 0) {
                    g_suppressEvents = true;
                    SetWindowTextW(g_monCtrls[i].hSizeEdit, norm);
                    g_suppressEvents = prevSuppress;
                }
            }
        } else if (normalize_ui) {
            double saved = 0.0;
            settings_lock();
            for (int k = 0; k < g_settings->known_monitor_count; k++) {
                if (_stricmp(g_settings->known_monitors[k].hardware_id, g_monCtrls[i].hardware_id) == 0) {
                    saved = g_settings->known_monitors[k].custom_diagonal_inches;
                    break;
                }
            }
            settings_unlock();
            wchar_t norm[32] = L"";
            format_size_input_w(saved, norm, 32);
            g_suppressEvents = true;
            SetWindowTextW(g_monCtrls[i].hSizeEdit, norm);
            g_suppressEvents = prevSuppress;
        }
    }
    g_suppressEvents = prevSuppress;
    if (any_changed) {
        settings_save_locked_snapshot();
        taskbar_engine_invalidate_cache();
    }
}

static void save_pending_monitor_clamps(bool normalize_ui) {
    g_dirtyMonClamp = false;
    if (!g_settings) return;
    bool prevSuppress = g_suppressEvents;
    bool any_changed = false;

    bool scale_mode = false;
    bool pts = false;
    settings_lock();
    scale_mode = g_settings->scale_clamped_brightness;
    pts = g_settings->use_points_for_brightness;
    settings_unlock();

    for (int i = 0; i < g_monCtrlCount; i++) {
        MonRowCtrls *mc = &g_monCtrls[i];
        if (!mc->hMinEdit || !mc->hMaxEdit || !IsWindow(mc->hMinEdit) || !IsWindow(mc->hMaxEdit)) continue;

        wchar_t minBuf[16] = L"", maxBuf[16] = L"";
        GetWindowTextW(mc->hMinEdit, minBuf, 16);
        GetWindowTextW(mc->hMaxEdit, maxBuf, 16);
        if (!normalize_ui && (!minBuf[0] || !maxBuf[0])) continue;

        int mn = minBuf[0] ? _wtoi(minBuf) : 0;
        int mx = maxBuf[0] ? _wtoi(maxBuf) : 100;
        if (mn < 0) mn = 0;
        if (mn > 100) mn = 100;
        if (mx < 0) mx = 0;
        if (mx > 100) mx = 100;

        if (mn > mx) {
            if (!normalize_ui) continue;
            mx = mn;
        }

        if (brightness_set_clamp_bounds(mc->hardware_id, mn, mx)) {
            any_changed = true;
        }
        mc->clamp_min = mn;
        mc->clamp_max = mx;

        if (normalize_ui) {
            wchar_t nMin[16], nMax[16];
            swprintf(nMin, 16, L"%d", mn);
            swprintf(nMax, 16, L"%d", mx);
            g_suppressEvents = true;
            if (wcscmp(minBuf, nMin) != 0) SetWindowTextW(mc->hMinEdit, nMin);
            if (wcscmp(maxBuf, nMax) != 0) SetWindowTextW(mc->hMaxEdit, nMax);
            g_suppressEvents = prevSuppress;
        }

        if (mc->is_connected && mc->supports_brightness && mc->hSlider && IsWindow(mc->hSlider)) {
            LONG_PTR style = GetWindowLongPtrW(mc->hSlider, GWL_STYLE);
            bool showRange = (!scale_mode && (mn > 0 || mx < 100));
            if (showRange) style |= TBS_ENABLESELRANGE;
            else style &= ~TBS_ENABLESELRANGE;
            SetWindowLongPtrW(mc->hSlider, GWL_STYLE, style);
            if (showRange) {
                SendMessageW(mc->hSlider, TBM_SETSEL, TRUE, MAKELONG(mn, mx));
            }

            MonitorInfo mi;
            char resolvedMc[128] = "";
            const char *mcLive = mc->hardware_id;
            if (brightness_resolve_monitor_id(mc->hardware_id, resolvedMc, sizeof(resolvedMc))) {
                mcLive = resolvedMc;
            }
            int cnt = brightness_get_count();
            for (int k = 0; k < cnt; k++) {
                if (brightness_get_info(k, &mi) && _stricmp(mi.hardware_id, mcLive) == 0) {
                    int uiVal = brightness_hw_to_ui(mi.current_brightness, mn, mx, scale_mode);
                    SendMessageW(mc->hSlider, TBM_SETPOS, TRUE, uiVal);
                    if (mc->hValLabel && IsWindow(mc->hValLabel)) {
                        wchar_t vbuf[32];
                        ui_format_brightness_text(uiVal, pts, vbuf, 32);
                        SetWindowTextW(mc->hValLabel, vbuf);
                    }
                    break;
                }
            }
            InvalidateRect(mc->hSlider, NULL, TRUE);
        }
    }
    g_suppressEvents = prevSuppress;
    if (any_changed) {
        settings_save_locked_snapshot();
        flyout_update_values();
    }
}

static void save_pending_idle_settings(bool normalize_ui) {
    g_dirtyIdle = false;
    if (!g_settings || !g_hIdleTimeEdit || !IsWindow(g_hIdleTimeEdit)) return;

    wchar_t buf[32] = L"";
    GetWindowTextW(g_hIdleTimeEdit, buf, 32);
    if (!normalize_ui && !buf[0]) return;

    int unitSel = (g_hIdleUnitCombo && IsWindow(g_hIdleUnitCombo))
        ? (int)SendMessageW(g_hIdleUnitCombo, CB_GETCURSEL, 0, 0) : 0;
    bool isSec = (unitSel == 1);
    int val = buf[0] ? _wtoi(buf) : (isSec ? 300 : 5);

    if (isSec) {
        if (!normalize_ui && val < 10) return;
        if (val < 10) val = 10;
        if (val > 86400) val = 86400;
    } else {
        if (!normalize_ui && val < 1) return;
        if (val < 1) val = 1;
        if (val > 1440) val = 1440;
    }
    int totalSec = isSec ? val : (val * 60);

    if (normalize_ui) {
        wchar_t norm[32];
        swprintf(norm, 32, L"%d", val);
        if (wcscmp(buf, norm) != 0) {
            bool prev = g_suppressEvents;
            g_suppressEvents = true;
            SetWindowTextW(g_hIdleTimeEdit, norm);
            g_suppressEvents = prev;
        }
    }

    settings_lock();
    bool changed = (g_settings->idle_dim_timeout_sec != totalSec);
    g_settings->idle_dim_timeout_sec = totalSec;
    settings_unlock();

    if (changed) {
        settings_save_locked_snapshot();
        if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_SYNC_TIMER, 0, 0);
    }
}

static int find_sched_index_by_id(const char *rule_id) {
    if (!g_settings || !rule_id || !*rule_id) return -1;
    for (int i = 0; i < g_settings->schedule_count; i++) {
        if (strcmp(g_settings->schedules[i].id, rule_id) == 0) return i;
    }
    return -1;
}

static void save_pending_schedule_edits(bool normalize_ui) {
    g_dirtySched = false;
    if (!g_settings || !g_schedCtrls) return;
    bool prev = g_suppressEvents;
    bool any_changed = false;

    for (int i = 0; i < g_schedCtrlCount; i++) {
        SchedCardCtrls *sc = &g_schedCtrls[i];
        if (!sc->hHourEdit || !IsWindow(sc->hHourEdit)) continue;

        wchar_t hBuf[16] = L"", mBuf[16] = L"", bBuf[16] = L"";
        GetWindowTextW(sc->hHourEdit, hBuf, 16);
        GetWindowTextW(sc->hMinEdit, mBuf, 16);
        GetWindowTextW(sc->hBriEdit, bBuf, 16);
        if (!normalize_ui && (!hBuf[0] || !mBuf[0] || !bBuf[0])) continue;

        int hr = hBuf[0] ? _wtoi(hBuf) : 0;
        int mn = mBuf[0] ? _wtoi(mBuf) : 0;
        int br = bBuf[0] ? _wtoi(bBuf) : 50;
        if (hr < 0) hr = 0;
        if (hr > 23) hr = 23;
        if (mn < 0) mn = 0;
        if (mn > 59) mn = 59;
        if (br < 0) br = 0;
        if (br > 100) br = 100;

        settings_lock();
        int idx = find_sched_index_by_id(sc->rule_id);
        if (idx >= 0) {
            BrightnessScheduleRule *sr = &g_settings->schedules[idx];
            if (sr->hour != hr || sr->minute != mn || sr->brightness != br) {
                sr->hour = hr;
                sr->minute = mn;
                sr->brightness = br;
                any_changed = true;
            }
        }
        settings_unlock();

        if (normalize_ui) {
            wchar_t nh[16], nm[16], nb[16];
            swprintf(nh, 16, L"%02d", hr);
            swprintf(nm, 16, L"%02d", mn);
            swprintf(nb, 16, L"%d", br);
            g_suppressEvents = true;
            if (wcscmp(hBuf, nh) != 0) SetWindowTextW(sc->hHourEdit, nh);
            if (wcscmp(mBuf, nm) != 0) SetWindowTextW(sc->hMinEdit, nm);
            if (wcscmp(bBuf, nb) != 0) SetWindowTextW(sc->hBriEdit, nb);
            g_suppressEvents = prev;
        }
    }
    g_suppressEvents = prev;

    if (any_changed) {
        settings_save_locked_snapshot();
        if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_SYNC_TIMER, 0, 0);
    }
}

static void save_pending_nicknames_and_sync_combos(void) {
    g_dirtyNickname = false;
    if (!g_settings) return;
    bool prevSuppress = g_suppressEvents;
    bool any_changed = false;
    for (int i = 0; i < g_monCtrlCount; i++) {
        if (g_monCtrls[i].hNickEdit && IsWindow(g_monCtrls[i].hNickEdit)) {
            wchar_t buf[64];
            GetWindowTextW(g_monCtrls[i].hNickEdit, buf, 64);
            if (brightness_set_nickname(g_monCtrls[i].hardware_id, buf)) {
                any_changed = true;
            }
        }
    }
    if (any_changed) {
        settings_save_locked_snapshot();

        /* Capture existing target IDs BEFORE overwriting g_sharedTargetIds */
        char (*selIds)[128] = (g_cardCtrlCount > 0)
            ? (char (*)[128])calloc((size_t)g_cardCtrlCount, sizeof(char[128]))
            : NULL;
        for (int c = 0; c < g_cardCtrlCount && selIds; c++) {
            HotkeyCardCtrls *cc = &g_cardCtrls[c];
            if (cc->hTargetCombo && IsWindow(cc->hTargetCombo)) {
                int prevSel = (int)SendMessageW(cc->hTargetCombo, CB_GETCURSEL, 0, 0);
                settings_copy_str(selIds[c], sizeof(selIds[c]), get_card_target_id(cc, prevSel));
            } else {
                settings_copy_str(selIds[c], sizeof(selIds[c]), "ALL");
            }
        }

        KnownMonitorView *known = (KnownMonitorView *)calloc(MAX_KNOWN_MONITORS, sizeof(KnownMonitorView));
        if (known && (g_cardCtrlCount == 0 || selIds)) {
            int knownCount = brightness_get_known_monitors(known, MAX_KNOWN_MONITORS);
            populate_shared_targets(known, knownCount);

            g_suppressEvents = true;
            for (int c = 0; c < g_cardCtrlCount; c++) {
                HotkeyCardCtrls *cc = &g_cardCtrls[c];
                if (!cc->hTargetCombo || !IsWindow(cc->hTargetCombo)) continue;
                const char *selId = selIds[c];

                SendMessageW(cc->hTargetCombo, CB_RESETCONTENT, 0, 0);
                cc->extra_target_id[0] = '\0';
                SendMessageW(cc->hTargetCombo, CB_ADDSTRING, 0, (LPARAM)L"All Displays");
                int newSel = (_stricmp(selId, "ALL") == 0 || !selId[0]) ? 0 : -1;
                cc->target_count = 1;

                for (int m = 0; m < knownCount && cc->target_count < g_sharedTargetCount; m++) {
                    wchar_t label[192];
                    format_monitor_target_label(&known[m], label, 192);
                    SendMessageW(cc->hTargetCombo, CB_ADDSTRING, 0, (LPARAM)label);
                    if (newSel == -1 && _stricmp(selId, known[m].hardware_id) == 0) newSel = cc->target_count;
                    cc->target_count++;
                }
                if (newSel == -1 && selId[0] && _stricmp(selId, "ALL") != 0) {
                    wchar_t unk[160], hwW[128];
                    utf8_to_wide(selId, hwW, 128);
                    swprintf(unk, 160, L"Display (%ls)", hwW);
                    settings_copy_str(cc->extra_target_id, sizeof(cc->extra_target_id), selId);
                    SendMessageW(cc->hTargetCombo, CB_ADDSTRING, 0, (LPARAM)unk);
                    newSel = cc->target_count;
                    cc->target_count++;
                }
                if (newSel == -1) newSel = 0;
                SendMessageW(cc->hTargetCombo, CB_SETCURSEL, (WPARAM)newSel, 0);
            }
            g_suppressEvents = prevSuppress;
        }
        free(known);
        free(selIds);
    }
}

static bool custom_matrix_name_exists(const AppSettings *s, const char *name, int skip_idx) {
    if (!s || !name || !*name) return false;
    if (mag_is_builtin_effect(name)) return true;
    for (int i = 0; i < s->custom_matrix_count && i < MAX_CUSTOM_MATRICES; i++) {
        if (i == skip_idx) continue;
        if (_stricmp(s->custom_matrices[i].name, name) == 0) return true;
    }
    return false;
}

static void copy_utf8_prefix(char *dst, size_t max_bytes, const char *src, size_t limit_bytes) {
    if (!dst || max_bytes == 0) return;
    if (!src) { dst[0] = '\0'; return; }
    size_t cap = (limit_bytes < max_bytes - 1) ? limit_bytes : (max_bytes - 1);
    size_t len = strnlen(src, cap);
    if (len == cap && src[len] != '\0') {
        while (len > 0 && ((unsigned char)src[len] & 0xC0) == 0x80) len--;
    }
    if (len > 0) memcpy(dst, src, len);
    dst[len] = '\0';
}

static void generate_unique_custom_name(const AppSettings *s, const char *base, char *out, size_t max_len) {
    char clean[64];
    copy_utf8_prefix(clean, sizeof(clean), (base && *base) ? base : "Custom Matrix", sizeof(clean) - 1);
    if (!custom_matrix_name_exists(s, clean, -1)) {
        settings_copy_str(out, max_len, clean);
        return;
    }
    for (int n = 2; n < 200; n++) {
        char candidate[64];
        char suffix[16];
        snprintf(suffix, sizeof(suffix), " %d", n);
        size_t slen = strlen(suffix);
        size_t keep = (sizeof(candidate) - 1 > slen) ? (sizeof(candidate) - 1 - slen) : 0;
        char prefix[64];
        copy_utf8_prefix(prefix, sizeof(prefix), clean, keep);
        size_t plen = strlen(prefix);
        if (plen + slen >= sizeof(candidate)) plen = sizeof(candidate) - 1 - slen;
        memcpy(candidate, prefix, plen);
        memcpy(candidate + plen, suffix, slen + 1);
        if (!custom_matrix_name_exists(s, candidate, -1)) {
            settings_copy_str(out, max_len, candidate);
            return;
        }
    }
    settings_copy_str(out, max_len, "Custom");
}

static void trim_wide_inplace(wchar_t *s) {
    if (!s) return;
    wchar_t *p = s;
    while (*p == L' ' || *p == L'\t' || *p == L'\r' || *p == L'\n') p++;
    if (p != s) memmove(s, p, (wcslen(p) + 1) * sizeof(wchar_t));
    size_t len = wcslen(s);
    while (len > 0 && (s[len - 1] == L' ' || s[len - 1] == L'\t' || s[len - 1] == L'\r' || s[len - 1] == L'\n')) {
        s[--len] = L'\0';
    }
}

static void apply_full_settings_snapshot(const AppSettings *snap) {
    if (!snap) return;
    startup_set(snap->start_on_login);

    if (g_hDaemonWnd) {
        PostMessageW(g_hDaemonWnd, WM_APP_APPLY_COLOR_EFFECT, 1, 1);
    }

    if (snap->auto_mode == AUTO_MODE_NONE) {
        taskbar_engine_restore(true);
    }
    flyout_hide();
    taskbar_engine_invalidate_cache();
    brightness_refresh_monitors();
    hotkeys_reload();
    if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_SYNC_TIMER, 0, 0);
}

/* ================= Page Window Procedure ================= */

static LRESULT CALLBACK PageWndProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam) {
    switch (uMsg) {
        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc;
            GetClientRect(hwnd, &rc);
            FillRect(hdc, &rc, g_brPage);

            if ((g_activeTab == 3 || g_activeTab == 4 || g_activeTab == 5 || g_activeTab == 6) && g_cardRectCount > 0) {
                for (int i = 0; i < g_cardRectCount; i++) {
                    FillRect(hdc, &g_cardRects[i].card_rect, g_cardRects[i].shaded ? g_brCardAlt : g_brCard);
                }
            }

            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_VSCROLL: {
            SCROLLINFO si;
            memset(&si, 0, sizeof(si));
            si.cbSize = sizeof(si);
            si.fMask = SIF_ALL;
            GetScrollInfo(hwnd, SB_VERT, &si);
            int pos = si.nPos;
            int step = ui_dip(36, g_dpi);
            switch (LOWORD(wParam)) {
                case SB_LINEUP:      pos -= step; break;
                case SB_LINEDOWN:    pos += step; break;
                case SB_PAGEUP:      pos -= (int)si.nPage; break;
                case SB_PAGEDOWN:    pos += (int)si.nPage; break;
                case SB_THUMBTRACK:  pos = si.nTrackPos; break;
                case SB_TOP:         pos = si.nMin; break;
                case SB_BOTTOM:      pos = si.nMax; break;
            }
            scroll_page_to(pos);
            return 0;
        }

        case WM_MOUSEWHEEL: {
            int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            int step = ui_dip(48, g_dpi);
            int lines = (delta > 0) ? -step : step;
            scroll_page_to(g_scrollY + lines);
            return 0;
        }

        case WM_TIMER:
            if (wParam == IDT_THRESHOLD_SAVE) {
                KillTimer(hwnd, IDT_THRESHOLD_SAVE);
                g_dirtyThreshold = false;
                if (g_settings && g_hThreshSlider) {
                    int pos = (int)SendMessageW(g_hThreshSlider, TBM_GETPOS, 0, 0);
                    settings_lock();
                    g_settings->large_screen_threshold = (double)pos;
                    settings_unlock();
                    settings_save_locked_snapshot();
                    taskbar_engine_invalidate_cache();
                }
                return 0;
            }
            if (wParam == IDT_NICKNAME_SAVE) {
                KillTimer(hwnd, IDT_NICKNAME_SAVE);
                g_dirtyNickname = false;
                save_pending_nicknames_and_sync_combos();
                return 0;
            }
            if (wParam == IDT_MON_SIZE_SAVE) {
                KillTimer(hwnd, IDT_MON_SIZE_SAVE);
                g_dirtyMonSize = false;
                save_pending_monitor_sizes(false);
                return 0;
            }
            if (wParam == IDT_MON_CLAMP_SAVE) {
                KillTimer(hwnd, IDT_MON_CLAMP_SAVE);
                g_dirtyMonClamp = false;
                save_pending_monitor_clamps(false);
                return 0;
            }
            if (wParam == IDT_HK_VAL_SAVE) {
                KillTimer(hwnd, IDT_HK_VAL_SAVE);
                g_dirtyHkVal = false;
                settings_save_locked_snapshot();
                hotkeys_reload();
                return 0;
            }
            if (wParam == IDT_IDLE_SAVE) {
                KillTimer(hwnd, IDT_IDLE_SAVE);
                g_dirtyIdle = false;
                save_pending_idle_settings(false);
                return 0;
            }
            if (wParam == IDT_SCHED_SAVE) {
                KillTimer(hwnd, IDT_SCHED_SAVE);
                g_dirtySched = false;
                save_pending_schedule_edits(false);
                return 0;
            }
            if (wParam == IDT_SOLAR_SAVE) {
                KillTimer(hwnd, IDT_SOLAR_SAVE);
                g_dirtySolar = false;
                save_pending_solar_settings(false);
                return 0;
            }
            if (wParam == IDT_CLR_TEMP_SAVE) {
                KillTimer(hwnd, IDT_CLR_TEMP_SAVE);
                g_dirtyClrTemp = false;
                settings_save_locked_snapshot();
                if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_APPLY_COLOR_EFFECT, 0, 0);
                return 0;
            }
            break;

        case WM_CTLCOLORSTATIC: {
            HDC hdc = (HDC)wParam;
            HWND hCtrl = (HWND)lParam;
            UINT id = (UINT)GetDlgCtrlID(hCtrl);

            if ((id >= IDC_CLR_CELL_BASE && id < IDC_CLR_CELL_BASE + 25) ||
                id == IDC_CLR_MAT_NAME || id == IDC_IMP_PATH_EDIT) {
                SetBkMode(hdc, OPAQUE);
                SetBkColor(hdc, RGB(248, 249, 250));
                SetTextColor(hdc, RGB(60, 65, 75));
                return (LRESULT)g_brCard;
            }

            bool inCard = false;
            bool inShadedCard = false;

            RECT rcCtrl;
            GetWindowRect(hCtrl, &rcCtrl);
            POINT pt = { rcCtrl.left + 2, rcCtrl.top + 2 };
            ScreenToClient(hwnd, &pt);
            for (int i = 0; i < g_cardRectCount; i++) {
                if (PtInRect(&g_cardRects[i].card_rect, pt)) {
                    inCard = true;
                    inShadedCard = g_cardRects[i].shaded;
                    break;
                }
            }

            SetBkMode(hdc, TRANSPARENT);
            COLORREF textCol = RGB(25, 25, 25);
            for (int c = 0; c < g_cardCtrlCount; c++) {
                if (g_cardCtrls[c].hStatusLabel == hCtrl && g_settings) {
                    int idx = g_cardCtrls[c].rule_index;
                    bool r_enabled = false, r_registered = false;
                    char r_acc[128] = "", r_key[64] = "";
                    bool valid = false;
                    settings_lock();
                    if (idx >= 0 && idx < g_settings->shortcut_count) {
                        const BrightnessShortcutRule *r = &g_settings->shortcuts[idx];
                        r_enabled = r->enabled;
                        r_registered = r->is_registered;
                        settings_copy_str(r_acc, sizeof(r_acc), r->accelerator);
                        settings_copy_str(r_key, sizeof(r_key), r->key);
                        valid = true;
                    }
                    settings_unlock();
                    if (valid) {
                        if (!r_enabled || (!r_acc[0] && (!r_key[0] || _stricmp(r_key, "None") == 0))) {
                            textCol = RGB(120, 125, 135);
                        } else if (r_registered) {
                            textCol = RGB(16, 124, 16);
                        } else {
                            textCol = RGB(196, 43, 28);
                        }
                    }
                    break;
                }
            }
            if (id == IDC_UPD_LAST_LABEL || id == IDC_ICON_MUTED_LABEL) {
                textCol = RGB(110, 115, 125);
            } else if (id == IDC_GEN_THRESH_LABEL && !IsWindowEnabled(hCtrl)) {
                textCol = RGB(145, 150, 158);
            } else if (id == IDC_GEN_THRESH_DETECTED) {
                if (g_threshStatusKind == 1) textCol = RGB(16, 124, 16);
                else if (g_threshStatusKind == 2) textCol = RGB(196, 43, 28);
                else textCol = RGB(110, 115, 125);
            } else if (id == IDC_IMP_STATUS) {
                textCol = g_impStatusIsError ? RGB(196, 43, 28) : RGB(16, 124, 16);
            }
            SetTextColor(hdc, textCol);
            return (LRESULT)(inCard ? (inShadedCard ? g_brCardAlt : g_brCard) : g_brPage);
        }

        case WM_CTLCOLORBTN: {
            HWND hCtrl = (HWND)lParam;
            UINT id = (UINT)GetDlgCtrlID(hCtrl);
            if (id >= IDC_ICON_HIDE_BASE && id < IDC_ICON_HIDE_BASE + MAX_TRAY_ICONS) {
                RECT rcCtrl;
                GetWindowRect(hCtrl, &rcCtrl);
                POINT pt = { rcCtrl.left + 2, rcCtrl.top + 2 };
                ScreenToClient(hwnd, &pt);
                for (int i = 0; i < g_cardRectCount; i++) {
                    if (PtInRect(&g_cardRects[i].card_rect, pt)) {
                        return (LRESULT)(g_cardRects[i].shaded ? g_brCardAlt : g_brCard);
                    }
                }
            }
            return (LRESULT)g_brPage;
        }

        case WM_DRAWITEM: {
            DRAWITEMSTRUCT *dis = (DRAWITEMSTRUCT *)lParam;
            if (dis && dis->CtlType == ODT_BUTTON &&
                dis->CtlID >= IDC_ICON_COLOR_BASE && dis->CtlID < IDC_ICON_COLOR_BASE + MAX_TRAY_ICONS) {
                int idx = (int)(dis->CtlID - IDC_ICON_COLOR_BASE);
                COLORREF swColor = RGB(255, 255, 255);
                settings_lock();
                if (g_settings && idx >= 0 && idx < g_settings->tray_icon_count) {
                    swColor = (COLORREF)g_settings->tray_icons[idx].text_color;
                }
                settings_unlock();

                HDC hdc = dis->hDC;
                RECT rc = dis->rcItem;
                bool pressed = (dis->itemState & ODS_SELECTED) != 0;
                HBRUSH brBg = CreateSolidBrush(pressed ? RGB(224, 228, 235) : RGB(244, 246, 249));
                HPEN penBd = CreatePen(PS_SOLID, 1, RGB(195, 200, 210));
                HGDIOBJ oldBr = SelectObject(hdc, brBg);
                HGDIOBJ oldPen = SelectObject(hdc, penBd);
                Rectangle(hdc, rc.left, rc.top, rc.right, rc.bottom);
                SelectObject(hdc, oldBr);
                SelectObject(hdc, oldPen);
                DeleteObject(brBg);
                DeleteObject(penBd);

                int swSz = ui_dip(14, g_dpi);
                int swPad = ui_dip(6, g_dpi);
                int swTop = rc.top + ((rc.bottom - rc.top) - swSz) / 2;
                RECT rcSw = { rc.left + swPad, swTop, rc.left + swPad + swSz, swTop + swSz };
                HBRUSH brSw = CreateSolidBrush(swColor);
                HPEN penSw = CreatePen(PS_SOLID, 1, RGB(130, 136, 146));
                oldBr = SelectObject(hdc, brSw);
                oldPen = SelectObject(hdc, penSw);
                Rectangle(hdc, rcSw.left, rcSw.top, rcSw.right, rcSw.bottom);
                SelectObject(hdc, oldBr);
                SelectObject(hdc, oldPen);
                DeleteObject(brSw);
                DeleteObject(penSw);

                wchar_t label[32];
                swprintf(label, 32, L"#%02X%02X%02X", GetRValue(swColor), GetGValue(swColor), GetBValue(swColor));
                RECT rcTxt = { rcSw.right + ui_dip(6, g_dpi), rc.top, rc.right - ui_dip(4, g_dpi), rc.bottom };
                SetBkMode(hdc, TRANSPARENT);
                SetTextColor(hdc, RGB(30, 34, 42));
                HGDIOBJ oldFont = SelectObject(hdc, g_fSmall ? g_fSmall : GetStockObject(DEFAULT_GUI_FONT));
                DrawTextW(hdc, label, -1, &rcTxt, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                SelectObject(hdc, oldFont);

                if (dis->itemState & ODS_FOCUS) {
                    RECT rcFoc = rc;
                    InflateRect(&rcFoc, -2, -2);
                    DrawFocusRect(hdc, &rcFoc);
                }
                return TRUE;
            }
            break;
        }

        case WM_HSCROLL: {
            if (g_suppressEvents) return 0;
            HWND hCtrl = (HWND)lParam;
            UINT id = (UINT)GetDlgCtrlID(hCtrl);

            if (id == IDC_GEN_THRESH_SLIDER) {
                int pos = (int)SendMessageW(hCtrl, TBM_GETPOS, 0, 0);
                if (g_hThreshLabel) {
                    wchar_t buf[64];
                    swprintf(buf, 64, L"Threshold: %d\"", pos);
                    SetWindowTextW(g_hThreshLabel, buf);
                }
                if (g_settings) {
                    settings_lock();
                    bool dis = g_settings->disable_large_screen_override;
                    LargeScreenDetectionMode dm = g_settings->detection_mode;
                    settings_unlock();
                    sync_large_screen_ui_controls(dis, pos, dm);
                }
                g_dirtyThreshold = true;
                SetTimer(hwnd, IDT_THRESHOLD_SAVE, 200, NULL);
                return 0;
            }

            if (id == IDC_CLR_TEMP_SLIDER) {
                int pos = (int)SendMessageW(hCtrl, TBM_GETPOS, 0, 0);
                if (g_hClrTempLabel) {
                    wchar_t buf[24];
                    swprintf(buf, 24, L"%dK", pos);
                    SetWindowTextW(g_hClrTempLabel, buf);
                }
                if (g_settings) {
                    settings_lock();
                    g_settings->color_temp_kelvin = pos;
                    settings_unlock();
                    if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_APPLY_COLOR_EFFECT, 0, 0);
                    g_dirtyClrTemp = true;
                    SetTimer(hwnd, IDT_CLR_TEMP_SAVE, 250, NULL);
                }
                return 0;
            }

            if (id == IDC_SOL_DAY_BRI_SLIDER || id == IDC_SOL_NIGHT_BRI_SLIDER ||
                id == IDC_SOL_DAY_K_SLIDER || id == IDC_SOL_NIGHT_K_SLIDER) {
                int pos = (int)SendMessageW(hCtrl, TBM_GETPOS, 0, 0);
                wchar_t buf[24];
                settings_lock();
                if (id == IDC_SOL_DAY_BRI_SLIDER) {
                    g_settings->solar_day_brightness = pos;
                    swprintf(buf, 24, L"%d%%", pos);
                    if (g_hSolDayBriLabel) SetWindowTextW(g_hSolDayBriLabel, buf);
                } else if (id == IDC_SOL_NIGHT_BRI_SLIDER) {
                    g_settings->solar_night_brightness = pos;
                    swprintf(buf, 24, L"%d%%", pos);
                    if (g_hSolNightBriLabel) SetWindowTextW(g_hSolNightBriLabel, buf);
                } else if (id == IDC_SOL_DAY_K_SLIDER) {
                    g_settings->solar_day_kelvin = pos;
                    swprintf(buf, 24, L"%dK", pos);
                    if (g_hSolDayKLabel) SetWindowTextW(g_hSolDayKLabel, buf);
                } else {
                    g_settings->solar_night_kelvin = pos;
                    swprintf(buf, 24, L"%dK", pos);
                    if (g_hSolNightKLabel) SetWindowTextW(g_hSolNightKLabel, buf);
                }
                settings_unlock();
                if (LOWORD(wParam) != TB_THUMBTRACK) {
                    settings_save_locked_snapshot();
                    if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_APPLY_COLOR_EFFECT, 1, 0);
                } else {
                    g_dirtySolar = true;
                    SetTimer(hwnd, IDT_SOLAR_SAVE, 250, NULL);
                }
                return 0;
            }

            if (id == IDC_IDLE_LEVEL_SLIDER) {
                int pos = (int)SendMessageW(hCtrl, TBM_GETPOS, 0, 0);
                if (g_hIdleLevelLabel) {
                    wchar_t buf[16];
                    swprintf(buf, 16, L"%d%%", pos);
                    SetWindowTextW(g_hIdleLevelLabel, buf);
                }
                if (g_settings) {
                    settings_lock();
                    bool changed = (g_settings->idle_dim_level != pos);
                    g_settings->idle_dim_level = pos;
                    settings_unlock();
                    if (changed && LOWORD(wParam) != TB_THUMBTRACK) {
                        settings_save_locked_snapshot();
                    } else if (changed) {
                        g_dirtyIdle = true;
                        SetTimer(hwnd, IDT_IDLE_SAVE, 250, NULL);
                    }
                }
                return 0;
            }

            if (id >= IDC_MON_SLIDER_BASE && id < IDC_MON_SLIDER_BASE + MAX_KNOWN_MONITORS) {
                if (LOWORD(wParam) == SB_ENDSCROLL) return 0;
                int rowIdx = (int)(id - IDC_MON_SLIDER_BASE);
                if (rowIdx >= 0 && rowIdx < g_monCtrlCount) {
                    int pos = (int)SendMessageW(hCtrl, TBM_GETPOS, 0, 0);
                    brightness_set_by_hardware_id(g_monCtrls[rowIdx].hardware_id, pos);
                }
                return 0;
            }
            break;
        }

        case WM_COMMAND: {
            if (g_suppressEvents || !g_settings) return 0;
            UINT id = LOWORD(wParam);
            UINT code = HIWORD(wParam);
            HWND hCtrl = (HWND)lParam;

            /* General Tab */
            if (id == IDC_GEN_AUTO_MODE && code == BN_CLICKED) {
                bool chk = (SendMessageW(hCtrl, BM_GETCHECK, 0, 0) == BST_CHECKED);
                settings_lock();
                g_settings->auto_mode = chk ? AUTO_MODE_AUTO : AUTO_MODE_NONE;
                settings_unlock();
                if (!chk) taskbar_engine_restore(true);
                settings_save_locked_snapshot();
                if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_SYNC_TIMER, 0, 0);
                return 0;
            }
            if (id == IDC_GEN_PER_MON && code == BN_CLICKED) {
                bool chk = (SendMessageW(hCtrl, BM_GETCHECK, 0, 0) == BST_CHECKED);
                settings_lock();
                g_settings->per_monitor_autohide = chk;
                settings_unlock();
                taskbar_engine_restore(true);
                settings_save_locked_snapshot();
                if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_SYNC_TIMER, 0, 0);
                return 0;
            }
            if (id == IDC_GEN_FILTER_MODE && code == CBN_SELCHANGE) {
                int sel = (int)SendMessageW(hCtrl, CB_GETCURSEL, 0, 0);
                if (sel < 0 || sel > 2) sel = 0;
                settings_lock();
                g_settings->taskbar_filter_mode = sel;
                settings_unlock();
                BOOL fEn = (sel != 0) ? TRUE : FALSE;
                if (g_hGenFilterList) EnableWindow(g_hGenFilterList, fEn);
                if (g_hGenFilterEdit) EnableWindow(g_hGenFilterEdit, fEn);
                if (g_hGenFilterAddBtn) EnableWindow(g_hGenFilterAddBtn, fEn);
                if (g_hGenFilterRemoveBtn) EnableWindow(g_hGenFilterRemoveBtn, fEn);
                if (g_hGenFilterBrowseBtn) EnableWindow(g_hGenFilterBrowseBtn, fEn);
                if (g_hGenFilterPickBtn) EnableWindow(g_hGenFilterPickBtn, fEn);
                settings_save_locked_snapshot();
                return 0;
            }
            if (id == IDC_GEN_FILTER_ADD && code == BN_CLICKED) {
                if (g_hGenFilterEdit) {
                    wchar_t wname[64] = L"";
                    GetWindowTextW(g_hGenFilterEdit, wname, 64);
                    trim_wide_inplace(wname);
                    if (wname[0]) {
                        char nameA[64] = "";
                        wide_to_utf8(wname, nameA, sizeof(nameA));
                        bool added = false;
                        settings_lock();
                        if (g_settings->taskbar_filter_count < MAX_TASKBAR_FILTER_APPS) {
                            bool dup = false;
                            for (int i = 0; i < g_settings->taskbar_filter_count; i++) {
                                if (_stricmp(g_settings->taskbar_filter_apps[i], nameA) == 0) { dup = true; break; }
                            }
                            if (!dup) {
                                settings_copy_str(g_settings->taskbar_filter_apps[g_settings->taskbar_filter_count++], 64, nameA);
                                added = true;
                            }
                        }
                        settings_unlock();
                        if (added) {
                            if (g_hGenFilterList) SendMessageW(g_hGenFilterList, LB_ADDSTRING, 0, (LPARAM)wname);
                            SetWindowTextW(g_hGenFilterEdit, L"");
                            settings_save_locked_snapshot();
                        }
                    }
                }
                return 0;
            }
            if (id == IDC_GEN_FILTER_REMOVE && code == BN_CLICKED) {
                if (g_hGenFilterList) {
                    int sel = (int)SendMessageW(g_hGenFilterList, LB_GETCURSEL, 0, 0);
                    if (sel >= 0) {
                        settings_lock();
                        if (sel < g_settings->taskbar_filter_count) {
                            memmove(g_settings->taskbar_filter_apps[sel], g_settings->taskbar_filter_apps[sel + 1],
                                    sizeof(g_settings->taskbar_filter_apps[0]) * (size_t)(g_settings->taskbar_filter_count - sel - 1));
                            g_settings->taskbar_filter_count--;
                        }
                        settings_unlock();
                        SendMessageW(g_hGenFilterList, LB_DELETESTRING, (WPARAM)sel, 0);
                        settings_save_locked_snapshot();
                    }
                }
                return 0;
            }
            if (id == IDC_GEN_FULLSCREEN && code == BN_CLICKED) {
                bool chk = (SendMessageW(hCtrl, BM_GETCHECK, 0, 0) == BST_CHECKED);
                settings_lock();
                g_settings->hide_taskbar_when_fullscreen = chk;
                settings_unlock();
                settings_save_locked_snapshot();
                return 0;
            }
            if (id == IDC_GEN_SHOW_EXIT && code == BN_CLICKED) {
                bool chk = (SendMessageW(hCtrl, BM_GETCHECK, 0, 0) == BST_CHECKED);
                settings_lock();
                g_settings->show_taskbar_when_exit = chk;
                settings_unlock();
                settings_save_locked_snapshot();
                return 0;
            }
            if (id == IDC_GEN_STARTUP && code == BN_CLICKED) {
                bool chk = (SendMessageW(hCtrl, BM_GETCHECK, 0, 0) == BST_CHECKED);
                bool applied = startup_set(chk);
                bool actual = applied ? chk : startup_is_enabled();
                if (actual != chk) {
                    g_suppressEvents = true;
                    SendMessageW(hCtrl, BM_SETCHECK, actual ? BST_CHECKED : BST_UNCHECKED, 0);
                    g_suppressEvents = false;
                }
                settings_lock();
                g_settings->start_on_login = actual;
                settings_unlock();
                settings_save_locked_snapshot();
                return 0;
            }
            if (id == IDC_GEN_DISABLE_LARGE && code == BN_CLICKED) {
                bool enable_override = (SendMessageW(hCtrl, BM_GETCHECK, 0, 0) == BST_CHECKED);
                bool disable_override = !enable_override;
                settings_lock();
                g_settings->disable_large_screen_override = disable_override;
                int curThresh = (int)g_settings->large_screen_threshold;
                LargeScreenDetectionMode dm = g_settings->detection_mode;
                settings_unlock();
                settings_save_locked_snapshot();
                taskbar_engine_invalidate_cache();
                sync_large_screen_ui_controls(disable_override, curThresh, dm);
                return 0;
            }
            if ((id == IDC_GEN_CLICK_COMBO || id == IDC_GEN_RIGHT_CLICK_COMBO) && code == CBN_SELCHANGE) {
                TrayClickAction fallback = (id == IDC_GEN_RIGHT_CLICK_COMBO)
                    ? CLICK_ACTION_OPEN_MENU : CLICK_ACTION_TOGGLE_INVERSION;
                TrayClickAction chosen = get_click_combo_action(hCtrl, fallback);
                settings_lock();
                if (id == IDC_GEN_RIGHT_CLICK_COMBO) {
                    g_settings->right_click_action = chosen;
                } else {
                    g_settings->click_action = chosen;
                }
                settings_unlock();
                settings_save_locked_snapshot();
                PostMessageW(g_hSettingsWnd, WM_APP_UI_REBUILD_TAB, 0, 0);
                return 0;
            }
            if ((id == IDC_GEN_CLICK_EFFECT_COMBO || id == IDC_GEN_RIGHT_CLICK_EFFECT_COMBO) && code == CBN_SELCHANGE) {
                char eff[64] = "";
                settings_lock();
                get_color_effect_combo_value(hCtrl, g_settings, eff, sizeof(eff));
                if (id == IDC_GEN_RIGHT_CLICK_EFFECT_COMBO) {
                    settings_copy_str(g_settings->right_click_effect, sizeof(g_settings->right_click_effect), eff);
                } else {
                    settings_copy_str(g_settings->click_effect, sizeof(g_settings->click_effect), eff);
                }
                settings_unlock();
                settings_save_locked_snapshot();
                return 0;
            }
            if (id == IDC_GEN_DETECT_COMBO && code == CBN_SELCHANGE) {
                int sel = (int)SendMessageW(hCtrl, CB_GETCURSEL, 0, 0);
                if (sel >= 0 && sel <= 1) {
                    settings_lock();
                    g_settings->detection_mode = (sel == 1) ? SCREEN_DETECTION_ANY : SCREEN_DETECTION_PRIMARY;
                    bool dis = g_settings->disable_large_screen_override;
                    int curThresh = (int)g_settings->large_screen_threshold;
                    LargeScreenDetectionMode dm = g_settings->detection_mode;
                    settings_unlock();
                    settings_save_locked_snapshot();
                    taskbar_engine_invalidate_cache();
                    sync_large_screen_ui_controls(dis, curThresh, dm);
                }
                return 0;
            }

            /* Color Tab */
            if (id == IDC_CLR_ENABLE && code == BN_CLICKED) {
                bool chk = (SendMessageW(hCtrl, BM_GETCHECK, 0, 0) == BST_CHECKED);
                settings_lock();
                g_settings->is_negative_enabled = chk;
                settings_unlock();
                if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_APPLY_COLOR_EFFECT, 0, 1);
                settings_save_locked_snapshot();
                return 0;
            }
            if (id == IDC_CLR_SMOOTH && code == BN_CLICKED) {
                bool chk = (SendMessageW(hCtrl, BM_GETCHECK, 0, 0) == BST_CHECKED);
                settings_lock();
                g_settings->smooth_transitions = chk;
                settings_unlock();
                if (g_hClrSmoothMsEdit) EnableWindow(g_hClrSmoothMsEdit, chk ? TRUE : FALSE);
                settings_save_locked_snapshot();
                return 0;
            }
            if (id == IDC_CLR_SMOOTH_MS && code == EN_KILLFOCUS) {
                wchar_t buf[16] = L"";
                GetWindowTextW(hCtrl, buf, 16);
                int ms = _wtoi(buf);
                if (ms < 100) ms = 100;
                if (ms > 3000) ms = 3000;
                swprintf(buf, 16, L"%d", ms);
                g_suppressEvents = true;
                SetWindowTextW(hCtrl, buf);
                g_suppressEvents = false;
                settings_lock();
                g_settings->smooth_transition_ms = ms;
                settings_unlock();
                settings_save_locked_snapshot();
                return 0;
            }
            if (id == IDC_CLR_TEMP_ENABLE && code == BN_CLICKED) {
                bool chk = (SendMessageW(hCtrl, BM_GETCHECK, 0, 0) == BST_CHECKED);
                settings_lock();
                g_settings->color_temp_enabled = chk;
                settings_unlock();
                if (g_hClrTempSlider) EnableWindow(g_hClrTempSlider, chk ? TRUE : FALSE);
                if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_APPLY_COLOR_EFFECT, 0, 1);
                settings_save_locked_snapshot();
                return 0;
            }
            if ((id == IDC_CLR_PAUSE_BROWSE || id == IDC_CLR_PAUSE_PICK) && code == BN_CLICKED) {
                wchar_t picked[64] = L"";
                bool ok = (id == IDC_CLR_PAUSE_BROWSE)
                    ? browse_exe_basename(g_hSettingsWnd, picked, 64)
                    : pick_running_app_menu(hCtrl, picked, 64);
                if (ok && picked[0] && g_hClrPauseEdit) {
                    SetWindowTextW(g_hClrPauseEdit, picked);
                    PostMessageW(g_hPageWnd, WM_COMMAND, MAKEWPARAM(IDC_CLR_PAUSE_ADD, BN_CLICKED), 0);
                }
                return 0;
            }
            if ((id == IDC_GEN_FILTER_BROWSE || id == IDC_GEN_FILTER_PICK) && code == BN_CLICKED) {
                wchar_t picked[64] = L"";
                bool ok = (id == IDC_GEN_FILTER_BROWSE)
                    ? browse_exe_basename(g_hSettingsWnd, picked, 64)
                    : pick_running_app_menu(hCtrl, picked, 64);
                if (ok && picked[0] && g_hGenFilterEdit) {
                    SetWindowTextW(g_hGenFilterEdit, picked);
                    PostMessageW(g_hPageWnd, WM_COMMAND, MAKEWPARAM(IDC_GEN_FILTER_ADD, BN_CLICKED), 0);
                }
                return 0;
            }
            if (id == IDC_CLR_PAUSE_ADD && code == BN_CLICKED) {
                if (g_hClrPauseEdit) {
                    wchar_t wname[64] = L"";
                    GetWindowTextW(g_hClrPauseEdit, wname, 64);
                    trim_wide_inplace(wname);
                    if (wname[0]) {
                        char nameA[64] = "";
                        wide_to_utf8(wname, nameA, sizeof(nameA));
                        bool added = false;
                        settings_lock();
                        if (g_settings->pause_app_count < MAX_PAUSE_APPS) {
                            bool dup = false;
                            for (int i = 0; i < g_settings->pause_app_count; i++) {
                                if (_stricmp(g_settings->pause_apps[i], nameA) == 0) { dup = true; break; }
                            }
                            if (!dup) {
                                settings_copy_str(g_settings->pause_apps[g_settings->pause_app_count++], 64, nameA);
                                added = true;
                            }
                        }
                        settings_unlock();
                        if (added) {
                            if (g_hClrPauseList) SendMessageW(g_hClrPauseList, LB_ADDSTRING, 0, (LPARAM)wname);
                            SetWindowTextW(g_hClrPauseEdit, L"");
                            settings_save_locked_snapshot();
                            if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_APPLY_COLOR_EFFECT, 0, 1);
                        }
                    }
                }
                return 0;
            }
            if (id == IDC_CLR_PAUSE_REMOVE && code == BN_CLICKED) {
                if (g_hClrPauseList) {
                    int sel = (int)SendMessageW(g_hClrPauseList, LB_GETCURSEL, 0, 0);
                    if (sel >= 0) {
                        settings_lock();
                        if (sel < g_settings->pause_app_count) {
                            memmove(g_settings->pause_apps[sel], g_settings->pause_apps[sel + 1],
                                    sizeof(g_settings->pause_apps[0]) * (size_t)(g_settings->pause_app_count - sel - 1));
                            g_settings->pause_app_count--;
                        }
                        settings_unlock();
                        SendMessageW(g_hClrPauseList, LB_DELETESTRING, (WPARAM)sel, 0);
                        settings_save_locked_snapshot();
                        if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_APPLY_COLOR_EFFECT, 0, 1);
                    }
                }
                return 0;
            }
            /* Icon Tab */
            if (id == IDC_ICON_ADD && code == BN_CLICKED) {
                bool added = false;
                settings_lock();
                if (g_settings->tray_icon_count < MAX_TRAY_ICONS) {
                    TrayIconConfig *ti = &g_settings->tray_icons[g_settings->tray_icon_count++];
                    memset(ti, 0, sizeof(*ti));
                    ti->metric = (g_settings->tray_icon_count == 1) ? TRAY_METRIC_ICON : TRAY_METRIC_BRIGHTNESS;
                    settings_copy_str(ti->target_monitor_id, sizeof(ti->target_monitor_id), "PRIMARY");
                    ti->text_color = RGB(255, 255, 255);
                    settings_copy_str(ti->font_name, sizeof(ti->font_name), "Segoe UI");
                    ti->hide_when_display_hidden = true;
                    ti->click_action = TRAY_CLICK_USE_GLOBAL;
                    ti->right_click_action = TRAY_CLICK_USE_GLOBAL;
                    added = true;
                }
                settings_unlock();
                if (added) {
                    settings_save_locked_snapshot();
                    if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_SYNC_TIMER, 0, 0);
                    PostMessageW(g_hSettingsWnd, WM_APP_UI_REBUILD_TAB, 0, 0);
                }
                return 0;
            }
            if (id >= IDC_ICON_DEL_BASE && id < IDC_ICON_DEL_BASE + MAX_TRAY_ICONS && code == BN_CLICKED) {
                int idx = (int)(id - IDC_ICON_DEL_BASE);
                settings_lock();
                if (idx >= 0 && idx < g_settings->tray_icon_count) {
                    memmove(&g_settings->tray_icons[idx],
                            &g_settings->tray_icons[idx + 1],
                            sizeof(TrayIconConfig) * (size_t)(g_settings->tray_icon_count - idx - 1));
                    g_settings->tray_icon_count--;
                }
                settings_unlock();
                settings_save_locked_snapshot();
                if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_SYNC_TIMER, 0, 0);
                PostMessageW(g_hSettingsWnd, WM_APP_UI_REBUILD_TAB, 0, 0);
                return 0;
            }
            if (id >= IDC_ICON_METRIC_BASE && id < IDC_ICON_METRIC_BASE + MAX_TRAY_ICONS && code == CBN_SELCHANGE) {
                int idx = (int)(id - IDC_ICON_METRIC_BASE);
                int sel = (int)SendMessageW(hCtrl, CB_GETCURSEL, 0, 0);
                if (sel < 0 || sel > 4) sel = 0;
                settings_lock();
                if (idx >= 0 && idx < g_settings->tray_icon_count) {
                    g_settings->tray_icons[idx].metric = (TrayIconMetric)sel;
                }
                settings_unlock();
                settings_save_locked_snapshot();
                if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_SYNC_TIMER, 0, 0);
                PostMessageW(g_hSettingsWnd, WM_APP_UI_REBUILD_TAB, 0, 0);
                return 0;
            }
            if (id >= IDC_ICON_MON_BASE && id < IDC_ICON_MON_BASE + MAX_TRAY_ICONS && code == CBN_SELCHANGE) {
                int idx = (int)(id - IDC_ICON_MON_BASE);
                int sel = (int)SendMessageW(hCtrl, CB_GETCURSEL, 0, 0);
                char targetId[128] = "PRIMARY";
                if (sel == 1) {
                    settings_copy_str(targetId, sizeof(targetId), "ALL");
                } else if (sel >= 2) {
                    KnownMonitorView known[MAX_KNOWN_MONITORS];
                    int knownCount = brightness_get_known_monitors(known, MAX_KNOWN_MONITORS);
                    if (sel - 2 < knownCount) {
                        settings_copy_str(targetId, sizeof(targetId), known[sel - 2].hardware_id);
                    }
                }
                settings_lock();
                if (idx >= 0 && idx < g_settings->tray_icon_count) {
                    settings_copy_str(g_settings->tray_icons[idx].target_monitor_id,
                                      sizeof(g_settings->tray_icons[idx].target_monitor_id), targetId);
                }
                settings_unlock();
                settings_save_locked_snapshot();
                if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_SYNC_TIMER, 0, 0);
                return 0;
            }
            if (id >= IDC_ICON_FONT_BASE && id < IDC_ICON_FONT_BASE + MAX_TRAY_ICONS && code == CBN_SELCHANGE) {
                int idx = (int)(id - IDC_ICON_FONT_BASE);
                int sel = (int)SendMessageW(hCtrl, CB_GETCURSEL, 0, 0);
                if (sel >= 0 && sel < ICON_FONT_CHOICE_COUNT) {
                    char fontA[32] = "Segoe UI";
                    wide_to_utf8(g_iconFontChoices[sel], fontA, sizeof(fontA));
                    settings_lock();
                    if (idx >= 0 && idx < g_settings->tray_icon_count) {
                        settings_copy_str(g_settings->tray_icons[idx].font_name,
                                          sizeof(g_settings->tray_icons[idx].font_name), fontA);
                    }
                    settings_unlock();
                    settings_save_locked_snapshot();
                    if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_SYNC_TIMER, 0, 0);
                }
                return 0;
            }
            if (id >= IDC_ICON_COLOR_BASE && id < IDC_ICON_COLOR_BASE + MAX_TRAY_ICONS && code == BN_CLICKED) {
                int idx = (int)(id - IDC_ICON_COLOR_BASE);
                static COLORREF customColors[16] = { 0 };
                COLORREF curColor = RGB(255, 255, 255);
                settings_lock();
                if (idx >= 0 && idx < g_settings->tray_icon_count) {
                    curColor = (COLORREF)g_settings->tray_icons[idx].text_color;
                }
                settings_unlock();
                CHOOSECOLORW cc;
                memset(&cc, 0, sizeof(cc));
                cc.lStructSize = sizeof(cc);
                cc.hwndOwner = g_hSettingsWnd;
                cc.lpCustColors = customColors;
                cc.rgbResult = curColor;
                cc.Flags = CC_FULLOPEN | CC_RGBINIT;
                if (ChooseColorW(&cc)) {
                    settings_lock();
                    if (idx >= 0 && idx < g_settings->tray_icon_count) {
                        g_settings->tray_icons[idx].text_color = (DWORD)cc.rgbResult;
                    }
                    settings_unlock();
                    wchar_t colLabel[32];
                    swprintf(colLabel, 32, L"#%02X%02X%02X",
                             GetRValue(cc.rgbResult), GetGValue(cc.rgbResult), GetBValue(cc.rgbResult));
                    SetWindowTextW(hCtrl, colLabel);
                    InvalidateRect(hCtrl, NULL, TRUE);
                    settings_save_locked_snapshot();
                    if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_SYNC_TIMER, 0, 0);
                }
                return 0;
            }
            if (id >= IDC_ICON_HIDE_BASE && id < IDC_ICON_HIDE_BASE + MAX_TRAY_ICONS && code == BN_CLICKED) {
                int idx = (int)(id - IDC_ICON_HIDE_BASE);
                bool chk = (SendMessageW(hCtrl, BM_GETCHECK, 0, 0) == BST_CHECKED);
                settings_lock();
                if (idx >= 0 && idx < g_settings->tray_icon_count) {
                    g_settings->tray_icons[idx].hide_when_display_hidden = chk;
                }
                settings_unlock();
                settings_save_locked_snapshot();
                if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_SYNC_TIMER, 0, 0);
                return 0;
            }
            if (((id >= IDC_ICON_LCLICK_BASE && id < IDC_ICON_LCLICK_BASE + MAX_TRAY_ICONS) ||
                 (id >= IDC_ICON_RCLICK_BASE && id < IDC_ICON_RCLICK_BASE + MAX_TRAY_ICONS)) &&
                code == CBN_SELCHANGE) {
                bool isRight = (id >= IDC_ICON_RCLICK_BASE);
                int idx = (int)(id - (isRight ? IDC_ICON_RCLICK_BASE : IDC_ICON_LCLICK_BASE));
                int chosen = get_icon_click_combo_action(hCtrl);
                settings_lock();
                if (idx >= 0 && idx < g_settings->tray_icon_count) {
                    if (isRight) {
                        g_settings->tray_icons[idx].right_click_action = chosen;
                    } else {
                        g_settings->tray_icons[idx].click_action = chosen;
                    }
                }
                settings_unlock();
                settings_save_locked_snapshot();
                PostMessageW(g_hSettingsWnd, WM_APP_UI_REBUILD_TAB, 0, 0);
                return 0;
            }
            if (((id >= IDC_ICON_LEFFECT_BASE && id < IDC_ICON_LEFFECT_BASE + MAX_TRAY_ICONS) ||
                 (id >= IDC_ICON_REFFECT_BASE && id < IDC_ICON_REFFECT_BASE + MAX_TRAY_ICONS)) &&
                code == CBN_SELCHANGE) {
                bool isRight = (id >= IDC_ICON_REFFECT_BASE);
                int idx = (int)(id - (isRight ? IDC_ICON_REFFECT_BASE : IDC_ICON_LEFFECT_BASE));
                char eff[64] = "";
                settings_lock();
                get_color_effect_combo_value(hCtrl, g_settings, eff, sizeof(eff));
                if (idx >= 0 && idx < g_settings->tray_icon_count) {
                    if (isRight) {
                        settings_copy_str(g_settings->tray_icons[idx].right_click_effect,
                                          sizeof(g_settings->tray_icons[idx].right_click_effect), eff);
                    } else {
                        settings_copy_str(g_settings->tray_icons[idx].click_effect,
                                          sizeof(g_settings->tray_icons[idx].click_effect), eff);
                    }
                }
                settings_unlock();
                settings_save_locked_snapshot();
                return 0;
            }
            /* Solar Tab */
            if (id == IDC_SOL_SCHED_ENABLE && code == BN_CLICKED) {
                bool chk = (SendMessageW(hCtrl, BM_GETCHECK, 0, 0) == BST_CHECKED);
                settings_lock();
                g_settings->solar_schedules_enabled = chk;
                settings_unlock();
                settings_save_locked_snapshot();
                if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_SYNC_TIMER, 0, 0);
                PostMessageW(g_hSettingsWnd, WM_APP_UI_REBUILD_TAB, 0, 0);
                return 0;
            }
            if (id == IDC_SOL_SCHED_ADD && code == BN_CLICKED) {
                bool added = false;
                settings_lock();
                if (g_settings->solar_schedule_count < MAX_SOLAR_SCHEDULE_RULES) {
                    SolarScheduleRule *sr = &g_settings->solar_schedules[g_settings->solar_schedule_count++];
                    memset(sr, 0, sizeof(*sr));
                    snprintf(sr->id, sizeof(sr->id), "solar_%lu_%d", (unsigned long)GetTickCount(), g_settings->solar_schedule_count);
                    sr->enabled = true;
                    sr->hour = 20;
                    sr->minute = 0;
                    sr->kelvin = 3400;
                    added = true;
                }
                settings_unlock();
                if (added) {
                    settings_save_locked_snapshot();
                    if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_SYNC_TIMER, 0, 0);
                    PostMessageW(g_hSettingsWnd, WM_APP_UI_REBUILD_TAB, 0, 0);
                }
                return 0;
            }
            if (id >= IDC_SOL_SCHED_EN_BASE && id < IDC_SOL_SCHED_EN_BASE + MAX_SOLAR_SCHEDULE_RULES && code == BN_CLICKED) {
                int idx = (int)(id - IDC_SOL_SCHED_EN_BASE);
                bool chk = (SendMessageW(hCtrl, BM_GETCHECK, 0, 0) == BST_CHECKED);
                settings_lock();
                if (idx >= 0 && idx < g_settings->solar_schedule_count) g_settings->solar_schedules[idx].enabled = chk;
                settings_unlock();
                settings_save_locked_snapshot();
                if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_SYNC_TIMER, 0, 0);
                return 0;
            }
            if (id >= IDC_SOL_SCHED_DEL_BASE && id < IDC_SOL_SCHED_DEL_BASE + MAX_SOLAR_SCHEDULE_RULES && code == BN_CLICKED) {
                int idx = (int)(id - IDC_SOL_SCHED_DEL_BASE);
                settings_lock();
                if (idx >= 0 && idx < g_settings->solar_schedule_count) {
                    memmove(&g_settings->solar_schedules[idx],
                            &g_settings->solar_schedules[idx + 1],
                            sizeof(SolarScheduleRule) * (size_t)(g_settings->solar_schedule_count - idx - 1));
                    g_settings->solar_schedule_count--;
                }
                settings_unlock();
                settings_save_locked_snapshot();
                if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_SYNC_TIMER, 0, 0);
                PostMessageW(g_hSettingsWnd, WM_APP_UI_REBUILD_TAB, 0, 0);
                return 0;
            }
            if ((id >= IDC_SOL_SCHED_HR_BASE && id < IDC_SOL_SCHED_HR_BASE + MAX_SOLAR_SCHEDULE_RULES) && code == EN_KILLFOCUS) {
                int idx = (int)(id - IDC_SOL_SCHED_HR_BASE);
                wchar_t buf[16] = L"";
                GetWindowTextW(hCtrl, buf, 16);
                int val = _wtoi(buf);
                if (val < 0) val = 0;
                if (val > 23) val = 23;
                swprintf(buf, 16, L"%02d", val);
                g_suppressEvents = true; SetWindowTextW(hCtrl, buf); g_suppressEvents = false;
                settings_lock();
                if (idx >= 0 && idx < g_settings->solar_schedule_count) g_settings->solar_schedules[idx].hour = val;
                settings_unlock();
                settings_save_locked_snapshot();
                return 0;
            }
            if ((id >= IDC_SOL_SCHED_MIN_BASE && id < IDC_SOL_SCHED_MIN_BASE + MAX_SOLAR_SCHEDULE_RULES) && code == EN_KILLFOCUS) {
                int idx = (int)(id - IDC_SOL_SCHED_MIN_BASE);
                wchar_t buf[16] = L"";
                GetWindowTextW(hCtrl, buf, 16);
                int val = _wtoi(buf);
                if (val < 0) val = 0;
                if (val > 59) val = 59;
                swprintf(buf, 16, L"%02d", val);
                g_suppressEvents = true; SetWindowTextW(hCtrl, buf); g_suppressEvents = false;
                settings_lock();
                if (idx >= 0 && idx < g_settings->solar_schedule_count) g_settings->solar_schedules[idx].minute = val;
                settings_unlock();
                settings_save_locked_snapshot();
                return 0;
            }
            if ((id >= IDC_SOL_SCHED_K_BASE && id < IDC_SOL_SCHED_K_BASE + MAX_SOLAR_SCHEDULE_RULES) && code == EN_KILLFOCUS) {
                int idx = (int)(id - IDC_SOL_SCHED_K_BASE);
                wchar_t buf[16] = L"";
                GetWindowTextW(hCtrl, buf, 16);
                int val = _wtoi(buf);
                if (val < 1900) val = 1900;
                if (val > 6500) val = 6500;
                swprintf(buf, 16, L"%d", val);
                g_suppressEvents = true; SetWindowTextW(hCtrl, buf); g_suppressEvents = false;
                settings_lock();
                if (idx >= 0 && idx < g_settings->solar_schedule_count) g_settings->solar_schedules[idx].kelvin = val;
                settings_unlock();
                settings_save_locked_snapshot();
                return 0;
            }
            if (id == IDC_SOL_ENABLE && code == BN_CLICKED) {
                bool chk = (SendMessageW(hCtrl, BM_GETCHECK, 0, 0) == BST_CHECKED);
                settings_lock();
                g_settings->solar_enabled = chk;
                bool cb = g_settings->solar_control_brightness;
                bool ck = g_settings->solar_control_kelvin;
                settings_unlock();
                sync_solar_ui_enabled(chk, cb, ck);
                settings_save_locked_snapshot();
                if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_APPLY_COLOR_EFFECT, 1, 1);
                return 0;
            }
            if ((id == IDC_SOL_CTRL_BRI || id == IDC_SOL_CTRL_K) && code == BN_CLICKED) {
                bool chk = (SendMessageW(hCtrl, BM_GETCHECK, 0, 0) == BST_CHECKED);
                settings_lock();
                if (id == IDC_SOL_CTRL_BRI) g_settings->solar_control_brightness = chk;
                else g_settings->solar_control_kelvin = chk;
                bool en = g_settings->solar_enabled;
                bool cb = g_settings->solar_control_brightness;
                bool ck = g_settings->solar_control_kelvin;
                settings_unlock();
                sync_solar_ui_enabled(en, cb, ck);
                settings_save_locked_snapshot();
                if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_APPLY_COLOR_EFFECT, 1, 1);
                return 0;
            }
            if (id == IDC_SOL_DETECT_BTN && code == BN_CLICKED) {
                if (InterlockedCompareExchange(&g_solDetecting, 1, 0) == 0) {
                    if (g_hSolDetectBtn) {
                        EnableWindow(g_hSolDetectBtn, FALSE);
                        SetWindowTextW(g_hSolDetectBtn, L"Detecting...");
                    }
                    HANDLE hTh = CreateThread(NULL, 0, detect_location_thread, NULL, 0, NULL);
                    if (hTh) CloseHandle(hTh);
                    else InterlockedExchange(&g_solDetecting, 0);
                }
                return 0;
            }
            if ((id == IDC_SOL_LAT_EDIT || id == IDC_SOL_LON_EDIT || id == IDC_SOL_TRANS_EDIT) && code == EN_CHANGE) {
                g_dirtySolar = true;
                SetTimer(hwnd, IDT_SOLAR_SAVE, 400, NULL);
                return 0;
            }
            if ((id == IDC_SOL_LAT_EDIT || id == IDC_SOL_LON_EDIT || id == IDC_SOL_TRANS_EDIT) && code == EN_KILLFOCUS) {
                KillTimer(hwnd, IDT_SOLAR_SAVE);
                g_dirtySolar = false;
                save_pending_solar_settings(true);
                return 0;
            }
            if (id == IDC_CLR_THEME_LIST && code == LBN_SELCHANGE) {
                int sel = (int)SendMessageW(hCtrl, LB_GETCURSEL, 0, 0);
                int builtinCount = mag_get_builtin_count();
                MAGCOLOREFFECT fx;
                char effName[64] = "";
                bool negEnabled = false;
                settings_lock();
                int customIdx = -1;
                bool validSel = false;
                if (sel >= 0 && sel < builtinCount) {
                    const char *bname = mag_get_builtin_name(sel);
                    if (bname) {
                        settings_copy_str(g_settings->active_color_effect, sizeof(g_settings->active_color_effect), bname);
                        validSel = true;
                    }
                } else if (sel >= builtinCount) {
                    int cidx = sel - builtinCount;
                    if (cidx >= 0 && cidx < g_settings->custom_matrix_count) {
                        settings_copy_str(g_settings->active_color_effect, sizeof(g_settings->active_color_effect),
                                          g_settings->custom_matrices[cidx].name);
                        customIdx = cidx;
                        validSel = true;
                    }
                }
                if (validSel) {
                    settings_copy_str(effName, sizeof(effName), g_settings->active_color_effect);
                    negEnabled = g_settings->is_negative_enabled;
                    mag_get_matrix_for_settings(effName, g_settings, &fx);
                }
                settings_unlock();
                if (validSel) {
                    g_suppressEvents = true;
                    populate_matrix_editor(effName, customIdx, &fx);
                    g_suppressEvents = false;
                    if (negEnabled && g_hDaemonWnd) {
                        PostMessageW(g_hDaemonWnd, WM_APP_APPLY_COLOR_EFFECT, 0, 1);
                    }
                    settings_save_locked_snapshot();
                }
                return 0;
            }
            if ((id == IDC_CLR_NEW_CUSTOM || id == IDC_CLR_CLONE_CUSTOM) && code == BN_CLICKED) {
                bool is_clone = (id == IDC_CLR_CLONE_CUSTOM);
                MAGCOLOREFFECT fx;
                bool negEnabled = false;
                settings_lock();
                if (g_settings->custom_matrix_count >= MAX_CUSTOM_MATRICES) {
                    settings_unlock();
                    MessageBoxW(g_hSettingsWnd, L"Maximum of 16 custom color matrices reached.", L"Custom Matrix Limit", MB_OK | MB_ICONINFORMATION);
                    return 0;
                }
                CustomColorMatrix *cm = &g_settings->custom_matrices[g_settings->custom_matrix_count];
                memset(cm, 0, sizeof(*cm));
                if (is_clone) {
                    char pref[58];
                    copy_utf8_prefix(pref, sizeof(pref), g_settings->active_color_effect, 56);
                    char base[64];
                    snprintf(base, sizeof(base), "%s Copy", pref);
                    generate_unique_custom_name(g_settings, base, cm->name, sizeof(cm->name));
                    MAGCOLOREFFECT srcEff;
                    mag_get_matrix_for_settings(g_settings->active_color_effect, g_settings, &srcEff);
                    memcpy(cm->matrix, srcEff.transform, sizeof(cm->matrix));
                } else {
                    generate_unique_custom_name(g_settings, "Custom Matrix", cm->name, sizeof(cm->name));
                    for (int i = 0; i < 5; i++) cm->matrix[i][i] = 1.0f;
                }
                g_settings->custom_matrix_count++;
                settings_copy_str(g_settings->active_color_effect, sizeof(g_settings->active_color_effect), cm->name);
                negEnabled = g_settings->is_negative_enabled;
                if (negEnabled) mag_get_matrix_for_settings(g_settings->active_color_effect, g_settings, &fx);
                settings_unlock();

                if (negEnabled && g_hDaemonWnd) {
                    PostMessageW(g_hDaemonWnd, WM_APP_APPLY_COLOR_EFFECT, 0, 1);
                }
                settings_save_locked_snapshot();
                PostMessageW(g_hSettingsWnd, WM_APP_UI_REBUILD_TAB, 0, 0);
                return 0;
            }
            if (id == IDC_CLR_DEL_CUSTOM && code == BN_CLICKED) {
                MAGCOLOREFFECT fx;
                bool negEnabled = false;
                bool deleted = false;
                settings_lock();
                int idx = g_clrListCustomIdx;
                if (idx >= 0 && idx < g_settings->custom_matrix_count) {
                    bool was_active = (_stricmp(g_settings->active_color_effect, g_settings->custom_matrices[idx].name) == 0);
                    memmove(&g_settings->custom_matrices[idx],
                            &g_settings->custom_matrices[idx + 1],
                            sizeof(CustomColorMatrix) * (size_t)(g_settings->custom_matrix_count - idx - 1));
                    g_settings->custom_matrix_count--;
                    if (was_active) {
                        settings_copy_str(g_settings->active_color_effect, sizeof(g_settings->active_color_effect), "Negative");
                    }
                    deleted = true;
                }
                negEnabled = g_settings->is_negative_enabled;
                if (deleted && negEnabled) mag_get_matrix_for_settings(g_settings->active_color_effect, g_settings, &fx);
                settings_unlock();

                if (deleted) {
                    g_clrListCustomIdx = -1;
                    if (negEnabled && g_hDaemonWnd) {
                        PostMessageW(g_hDaemonWnd, WM_APP_APPLY_COLOR_EFFECT, 0, 1);
                    }
                    settings_save_locked_snapshot();
                    PostMessageW(g_hSettingsWnd, WM_APP_UI_REBUILD_TAB, 0, 0);
                }
                return 0;
            }
            if (id == IDC_CLR_MAT_RESET && code == BN_CLICKED) {
                g_suppressEvents = true;
                for (int r = 0; r < 5; r++) {
                    for (int c = 0; c < 5; c++) {
                        if (g_hClrCells[r][c]) {
                            SetWindowTextW(g_hClrCells[r][c], (r == c) ? L"1" : L"0");
                        }
                    }
                }
                g_suppressEvents = false;
                return 0;
            }
            if (id == IDC_CLR_MAT_SAVE && code == BN_CLICKED) {
                if (g_clrListCustomIdx < 0) return 0;
                wchar_t nameW[128] = L"";
                if (g_hClrMatName) GetWindowTextW(g_hClrMatName, nameW, 128);
                trim_wide_inplace(nameW);
                char newName[64] = "";
                wide_to_utf8(nameW, newName, sizeof(newName));
                if (!newName[0]) {
                    MessageBoxW(g_hSettingsWnd, L"Please enter a non-empty name for the custom matrix.", L"Invalid Matrix Name", MB_OK | MB_ICONWARNING);
                    return 0;
                }
                if (mag_is_builtin_effect(newName)) {
                    MessageBoxW(g_hSettingsWnd, L"That name is reserved for a built-in preset. Please choose another name.", L"Invalid Matrix Name", MB_OK | MB_ICONWARNING);
                    return 0;
                }

                float parsedMat[5][5];
                for (int r = 0; r < 5; r++) {
                    for (int c = 0; c < 5; c++) {
                        wchar_t cbuf[64] = L"";
                        if (g_hClrCells[r][c]) GetWindowTextW(g_hClrCells[r][c], cbuf, 64);
                        trim_wide_inplace(cbuf);
                        wchar_t *endptr = NULL;
                        double dv = wcstod(cbuf, &endptr);
                        if (!cbuf[0] || endptr == cbuf || *endptr != L'\0' || !isfinite(dv) || !isfinite((float)dv)) {
                            wchar_t msg[128];
                            swprintf(msg, 128, L"Invalid number at Row %d, Column %d.", r + 1, c + 1);
                            MessageBoxW(g_hSettingsWnd, msg, L"Invalid Matrix Value", MB_OK | MB_ICONWARNING);
                            return 0;
                        }
                        parsedMat[r][c] = (float)dv;
                    }
                }

                settings_lock();
                if (g_clrListCustomIdx >= g_settings->custom_matrix_count) {
                    settings_unlock();
                    return 0;
                }
                if (custom_matrix_name_exists(g_settings, newName, g_clrListCustomIdx)) {
                    settings_unlock();
                    MessageBoxW(g_hSettingsWnd, L"Another custom matrix already uses that name.", L"Duplicate Matrix Name", MB_OK | MB_ICONWARNING);
                    return 0;
                }
                CustomColorMatrix *cm = &g_settings->custom_matrices[g_clrListCustomIdx];
                settings_copy_str(cm->name, sizeof(cm->name), newName);
                memcpy(cm->matrix, parsedMat, sizeof(parsedMat));
                settings_copy_str(g_settings->active_color_effect, sizeof(g_settings->active_color_effect), cm->name);
                bool negEnabled = g_settings->is_negative_enabled;
                MAGCOLOREFFECT fx;
                if (negEnabled) mag_get_matrix_for_settings(g_settings->active_color_effect, g_settings, &fx);
                settings_unlock();

                if (negEnabled && g_hDaemonWnd) {
                    PostMessageW(g_hDaemonWnd, WM_APP_APPLY_COLOR_EFFECT, 0, 1);
                }
                settings_save_locked_snapshot();
                PostMessageW(g_hSettingsWnd, WM_APP_UI_REBUILD_TAB, 0, 0);
                return 0;
            }

            /* Updates Tab */
            if (id == IDC_UPD_AUTO_CHECK && code == BN_CLICKED) {
                bool chk = (SendMessageW(hCtrl, BM_GETCHECK, 0, 0) == BST_CHECKED);
                settings_lock();
                g_settings->check_for_updates = chk;
                settings_unlock();
                if (g_hUpdFreqCombo) EnableWindow(g_hUpdFreqCombo, chk ? TRUE : FALSE);
                if (g_hUpdShowNotify) EnableWindow(g_hUpdShowNotify, chk ? TRUE : FALSE);
                if (g_hUpdAutoInstall) EnableWindow(g_hUpdAutoInstall, chk ? TRUE : FALSE);
                settings_save_locked_snapshot();
                if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_SYNC_TIMER, 0, 0);
                return 0;
            }
            if (id == IDC_UPD_SHOW_NOTIFY && code == BN_CLICKED) {
                bool chk = (SendMessageW(hCtrl, BM_GETCHECK, 0, 0) == BST_CHECKED);
                settings_lock();
                g_settings->show_update_notification = chk;
                settings_unlock();
                settings_save_locked_snapshot();
                return 0;
            }
            if (id == IDC_UPD_AUTO_INSTALL && code == BN_CLICKED) {
                bool chk = (SendMessageW(hCtrl, BM_GETCHECK, 0, 0) == BST_CHECKED);
                settings_lock();
                g_settings->auto_install_updates = chk;
                settings_unlock();
                settings_save_locked_snapshot();
                return 0;
            }
            if (id == IDC_UPD_SHOW_BADGE && code == BN_CLICKED) {
                bool chk = (SendMessageW(hCtrl, BM_GETCHECK, 0, 0) == BST_CHECKED);
                settings_lock();
                g_settings->show_update_badge = chk;
                settings_unlock();
                settings_save_locked_snapshot();
                tray_sync_icons(g_settings);
                settings_ui_refresh_update_badge();
                return 0;
            }
            if (id == IDC_UPD_PRERELEASE && code == BN_CLICKED) {
                bool chk = (SendMessageW(hCtrl, BM_GETCHECK, 0, 0) == BST_CHECKED);
                settings_lock();
                g_settings->include_prereleases = chk;
                settings_unlock();
                settings_save_locked_snapshot();
                return 0;
            }
            if (id == IDC_UPD_FREQ_COMBO && code == CBN_SELCHANGE) {
                int sel = (int)SendMessageW(hCtrl, CB_GETCURSEL, 0, 0);
                if (sel >= 0 && sel <= 3) {
                    settings_lock();
                    g_settings->update_frequency = (UpdateFrequency)sel;
                    settings_unlock();
                    settings_save_locked_snapshot();
                    if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_SYNC_TIMER, 0, 0);
                }
                return 0;
            }

            /* Schedules & Idle Tab */
            if (id == IDC_IDLE_ENABLE && code == BN_CLICKED) {
                bool chk = (SendMessageW(hCtrl, BM_GETCHECK, 0, 0) == BST_CHECKED);
                settings_lock();
                g_settings->idle_dim_enabled = chk;
                settings_unlock();
                sync_idle_ui_enabled(chk);
                settings_save_locked_snapshot();
                if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_SYNC_TIMER, 0, 0);
                return 0;
            }
            if (id == IDC_IDLE_TIME_EDIT && code == EN_CHANGE) {
                g_dirtyIdle = true;
                SetTimer(hwnd, IDT_IDLE_SAVE, 350, NULL);
                return 0;
            }
            if (id == IDC_IDLE_TIME_EDIT && code == EN_KILLFOCUS) {
                KillTimer(hwnd, IDT_IDLE_SAVE);
                g_dirtyIdle = false;
                save_pending_idle_settings(true);
                return 0;
            }
            if (id == IDC_IDLE_UNIT_COMBO && code == CBN_SELCHANGE) {
                int sel = (int)SendMessageW(hCtrl, CB_GETCURSEL, 0, 0);
                bool toSec = (sel == 1);
                settings_lock();
                int curSec = g_settings->idle_dim_timeout_sec;
                settings_unlock();
                int disp = toSec ? curSec : ((curSec + 59) / 60);
                if (toSec) {
                    if (disp < 10) disp = 10;
                    if (disp > 86400) disp = 86400;
                } else {
                    if (disp < 1) disp = 1;
                    if (disp > 1440) disp = 1440;
                }
                int newSec = toSec ? disp : (disp * 60);
                settings_lock();
                g_settings->idle_dim_timeout_sec = newSec;
                settings_unlock();
                g_suppressEvents = true;
                if (g_hIdleTimeUd) {
                    SendMessageW(g_hIdleTimeUd, UDM_SETRANGE32, toSec ? 10 : 1, toSec ? 86400 : 1440);
                    SendMessageW(g_hIdleTimeUd, UDM_SETPOS32, 0, disp);
                }
                g_suppressEvents = false;
                settings_save_locked_snapshot();
                if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_SYNC_TIMER, 0, 0);
                return 0;
            }
            if (id == IDC_SCHED_ENABLE && code == BN_CLICKED) {
                bool chk = (SendMessageW(hCtrl, BM_GETCHECK, 0, 0) == BST_CHECKED);
                settings_lock();
                g_settings->schedules_enabled = chk;
                settings_unlock();
                settings_save_locked_snapshot();
                if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_SYNC_TIMER, 0, 0);
                return 0;
            }
            if (id == IDC_SCHED_ADD && code == BN_CLICKED) {
                flush_dirty_page_edits();
                bool added = false;
                settings_lock();
                if (g_settings->schedule_count < MAX_SCHEDULE_RULES) {
                    BrightnessScheduleRule *sr = &g_settings->schedules[g_settings->schedule_count++];
                    memset(sr, 0, sizeof(*sr));
                    settings_generate_guid(sr->id, sizeof(sr->id));
                    sr->enabled = true;
                    sr->hour = 22;
                    sr->minute = 0;
                    sr->brightness = 30;
                    settings_copy_str(sr->target_monitor_id, sizeof(sr->target_monitor_id), "ALL");
                    sr->effect_action = SCHED_EFFECT_NONE;
                    added = true;
                }
                settings_unlock();
                if (added) {
                    settings_save_locked_snapshot();
                    if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_SYNC_TIMER, 0, 0);
                    PostMessageW(g_hSettingsWnd, WM_APP_UI_REBUILD_TAB, 0, 0);
                }
                return 0;
            }
            if (id >= IDC_SCHED_EN_BASE && id < IDC_SCHED_EN_BASE + MAX_SCHEDULE_RULES && code == BN_CLICKED) {
                int idx = (int)(id - IDC_SCHED_EN_BASE);
                if (g_schedCtrls && idx >= 0 && idx < g_schedCtrlCount) {
                    bool chk = (SendMessageW(hCtrl, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    settings_lock();
                    int sIdx = find_sched_index_by_id(g_schedCtrls[idx].rule_id);
                    if (sIdx >= 0) g_settings->schedules[sIdx].enabled = chk;
                    settings_unlock();
                    settings_save_locked_snapshot();
                    if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_SYNC_TIMER, 0, 0);
                }
                return 0;
            }
            if (id >= IDC_SCHED_DEL_BASE && id < IDC_SCHED_DEL_BASE + MAX_SCHEDULE_RULES && code == BN_CLICKED) {
                int idx = (int)(id - IDC_SCHED_DEL_BASE);
                if (g_schedCtrls && idx >= 0 && idx < g_schedCtrlCount) {
                    flush_dirty_page_edits();
                    const char *rid = g_schedCtrls[idx].rule_id;
                    settings_lock();
                    for (int k = 0; k < g_settings->schedule_count; k++) {
                        if (strcmp(g_settings->schedules[k].id, rid) == 0) {
                            memmove(&g_settings->schedules[k], &g_settings->schedules[k + 1],
                                    sizeof(BrightnessScheduleRule) * (size_t)(g_settings->schedule_count - k - 1));
                            g_settings->schedule_count--;
                            break;
                        }
                    }
                    settings_unlock();
                    settings_save_locked_snapshot();
                    if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_SYNC_TIMER, 0, 0);
                    PostMessageW(g_hSettingsWnd, WM_APP_UI_REBUILD_TAB, 0, 0);
                }
                return 0;
            }
            if (((id >= IDC_SCHED_HR_BASE && id < IDC_SCHED_HR_BASE + MAX_SCHEDULE_RULES) ||
                 (id >= IDC_SCHED_MIN_BASE && id < IDC_SCHED_MIN_BASE + MAX_SCHEDULE_RULES) ||
                 (id >= IDC_SCHED_BRI_BASE && id < IDC_SCHED_BRI_BASE + MAX_SCHEDULE_RULES)) && code == EN_CHANGE) {
                g_dirtySched = true;
                SetTimer(hwnd, IDT_SCHED_SAVE, 350, NULL);
                return 0;
            }
            if (((id >= IDC_SCHED_HR_BASE && id < IDC_SCHED_HR_BASE + MAX_SCHEDULE_RULES) ||
                 (id >= IDC_SCHED_MIN_BASE && id < IDC_SCHED_MIN_BASE + MAX_SCHEDULE_RULES) ||
                 (id >= IDC_SCHED_BRI_BASE && id < IDC_SCHED_BRI_BASE + MAX_SCHEDULE_RULES)) && code == EN_KILLFOCUS) {
                KillTimer(hwnd, IDT_SCHED_SAVE);
                g_dirtySched = false;
                save_pending_schedule_edits(true);
                return 0;
            }
            if (id >= IDC_SCHED_TGT_BASE && id < IDC_SCHED_TGT_BASE + MAX_SCHEDULE_RULES && code == CBN_SELCHANGE) {
                int idx = (int)(id - IDC_SCHED_TGT_BASE);
                if (g_schedCtrls && idx >= 0 && idx < g_schedCtrlCount) {
                    int sel = (int)SendMessageW(hCtrl, CB_GETCURSEL, 0, 0);
                    if (sel >= 0 && sel < g_schedCtrls[idx].target_count) {
                        const char *tid = "ALL";
                        if (g_sharedTargetIds && sel < g_sharedTargetCount) tid = g_sharedTargetIds[sel];
                        else if (g_schedCtrls[idx].extra_target_id[0]) tid = g_schedCtrls[idx].extra_target_id;
                        settings_lock();
                        int sIdx = find_sched_index_by_id(g_schedCtrls[idx].rule_id);
                        if (sIdx >= 0) {
                            settings_copy_str(g_settings->schedules[sIdx].target_monitor_id,
                                              sizeof(g_settings->schedules[sIdx].target_monitor_id), tid);
                        }
                        settings_unlock();
                        settings_save_locked_snapshot();
                    }
                }
                return 0;
            }
            if (id >= IDC_SCHED_FX_BASE && id < IDC_SCHED_FX_BASE + MAX_SCHEDULE_RULES && code == CBN_SELCHANGE) {
                int idx = (int)(id - IDC_SCHED_FX_BASE);
                if (g_schedCtrls && idx >= 0 && idx < g_schedCtrlCount) {
                    int sel = (int)SendMessageW(hCtrl, CB_GETCURSEL, 0, 0);
                    if (sel >= 0 && sel < g_schedCtrls[idx].effect_count) {
                        settings_lock();
                        int sIdx = find_sched_index_by_id(g_schedCtrls[idx].rule_id);
                        if (sIdx >= 0) {
                            g_settings->schedules[sIdx].effect_action = (ScheduleEffectAction)g_schedCtrls[idx].effect_actions[sel];
                            settings_copy_str(g_settings->schedules[sIdx].effect_name,
                                              sizeof(g_settings->schedules[sIdx].effect_name),
                                              g_schedCtrls[idx].effect_names[sel]);
                        }
                        settings_unlock();
                        settings_save_locked_snapshot();
                    }
                }
                return 0;
            }
            if (id == IDC_UPD_CHECK_NOW && code == BN_CLICKED) {
                if (g_hUpdCheckBtn) {
                    EnableWindow(g_hUpdCheckBtn, FALSE);
                    SetWindowTextW(g_hUpdCheckBtn, L"Checking...");
                }
                updater_check_async(g_hDaemonWnd, true, g_settings);
                if (g_hUpdLastLabel) {
                    wchar_t lastBuf[128];
                    settings_lock();
                    format_last_check_text(g_settings->last_update_check, lastBuf, 128);
                    settings_unlock();
                    SetWindowTextW(g_hUpdLastLabel, lastBuf);
                }
                return 0;
            }

            /* Brightness Tab: Unit, Link, Clamp Mode & Add Hotkey */
            if (id == IDC_BRI_UNIT_COMBO && code == CBN_SELCHANGE) {
                int sel = (int)SendMessageW(hCtrl, CB_GETCURSEL, 0, 0);
                bool pts = (sel == 1);
                settings_lock();
                g_settings->use_points_for_brightness = pts;
                settings_unlock();
                settings_save_locked_snapshot();
                for (int i = 0; i < g_monCtrlCount; i++) {
                    if (g_monCtrls[i].is_connected && g_monCtrls[i].hSlider && g_monCtrls[i].hValLabel) {
                        int val = (int)SendMessageW(g_monCtrls[i].hSlider, TBM_GETPOS, 0, 0);
                        wchar_t vbuf[32];
                        ui_format_brightness_text(val, pts, vbuf, 32);
                        SetWindowTextW(g_monCtrls[i].hValLabel, vbuf);
                    }
                }
                flyout_update_values();
                return 0;
            }

            if (id == IDC_BRI_LINK_CHECK && code == BN_CLICKED) {
                bool chk = (SendMessageW(hCtrl, BM_GETCHECK, 0, 0) == BST_CHECKED);
                settings_lock();
                g_settings->link_brightness = chk;
                settings_unlock();
                settings_save_locked_snapshot();
                return 0;
            }

            if (id == IDC_BRI_CLAMP_MODE && code == CBN_SELCHANGE) {
                int sel = (int)SendMessageW(hCtrl, CB_GETCURSEL, 0, 0);
                bool scale_mode = (sel == 1);
                settings_lock();
                g_settings->scale_clamped_brightness = scale_mode;
                settings_unlock();
                settings_save_locked_snapshot();
                flyout_update_values();
                PostMessageW(g_hSettingsWnd, WM_APP_UI_REBUILD_TAB, 0, 0);
                return 0;
            }

            if (id == IDC_BRI_ADD_HOTKEY && code == BN_CLICKED) {
                flush_dirty_page_edits();
                bool added = false;
                settings_lock();
                if (g_settings->shortcut_count < MAX_SHORTCUT_RULES) {
                    BrightnessShortcutRule *r = &g_settings->shortcuts[g_settings->shortcut_count++];
                    memset(r, 0, sizeof(*r));
                    settings_generate_guid(r->id, sizeof(r->id));
                    strncpy(r->target_monitor_id, "ALL", sizeof(r->target_monitor_id) - 1);
                    r->action = SHORTCUT_INCREASE;
                    r->value = 5;
                    strncpy(r->unit, g_settings->use_points_for_brightness ? "pts" : "%", sizeof(r->unit) - 1);
                    strncpy(r->modifiers, "Control", sizeof(r->modifiers) - 1);
                    strncpy(r->key, "None", sizeof(r->key) - 1);
                    r->enabled = true;
                    added = true;
                }
                settings_unlock();
                if (added) {
                    settings_save_locked_snapshot();
                    hotkeys_reload();
                    PostMessageW(g_hSettingsWnd, WM_APP_UI_REBUILD_TAB, 0, 0);
                }
                return 0;
            }

            /* Monitor Nickname Edit */
            if (id >= IDC_MON_NICK_BASE && id < IDC_MON_NICK_BASE + MAX_KNOWN_MONITORS && code == EN_CHANGE) {
                g_dirtyNickname = true;
                SetTimer(hwnd, IDT_NICKNAME_SAVE, 350, NULL);
                return 0;
            }
            if (id >= IDC_MON_NICK_BASE && id < IDC_MON_NICK_BASE + MAX_KNOWN_MONITORS && code == EN_KILLFOCUS) {
                KillTimer(hwnd, IDT_NICKNAME_SAVE);
                g_dirtyNickname = false;
                save_pending_nicknames_and_sync_combos();
                return 0;
            }

            /* Monitor Size Override Edit */
            if (id >= IDC_MON_SIZE_BASE && id < IDC_MON_SIZE_BASE + MAX_KNOWN_MONITORS && code == EN_CHANGE) {
                g_dirtyMonSize = true;
                SetTimer(hwnd, IDT_MON_SIZE_SAVE, 400, NULL);
                return 0;
            }
            if (id >= IDC_MON_SIZE_BASE && id < IDC_MON_SIZE_BASE + MAX_KNOWN_MONITORS && code == EN_KILLFOCUS) {
                KillTimer(hwnd, IDT_MON_SIZE_SAVE);
                g_dirtyMonSize = false;
                save_pending_monitor_sizes(true);
                return 0;
            }

            /* Monitor Min/Max Clamp Edits */
            if (((id >= IDC_MON_MIN_BASE && id < IDC_MON_MIN_BASE + MAX_KNOWN_MONITORS) ||
                 (id >= IDC_MON_MAX_BASE && id < IDC_MON_MAX_BASE + MAX_KNOWN_MONITORS)) && code == EN_CHANGE) {
                g_dirtyMonClamp = true;
                SetTimer(hwnd, IDT_MON_CLAMP_SAVE, 400, NULL);
                return 0;
            }
            if (((id >= IDC_MON_MIN_BASE && id < IDC_MON_MIN_BASE + MAX_KNOWN_MONITORS) ||
                 (id >= IDC_MON_MAX_BASE && id < IDC_MON_MAX_BASE + MAX_KNOWN_MONITORS)) && code == EN_KILLFOCUS) {
                KillTimer(hwnd, IDT_MON_CLAMP_SAVE);
                g_dirtyMonClamp = false;
                save_pending_monitor_clamps(true);
                return 0;
            }

            /* Remove Offline Monitor */
            if (id >= IDC_MON_REMOVE_BASE && id < IDC_MON_REMOVE_BASE + MAX_KNOWN_MONITORS && code == BN_CLICKED) {
                int idx = (int)(id - IDC_MON_REMOVE_BASE);
                if (idx >= 0 && idx < g_monCtrlCount) {
                    flush_dirty_page_edits();
                    brightness_forget_monitor(g_monCtrls[idx].hardware_id);
                    PostMessageW(g_hSettingsWnd, WM_APP_UI_REBUILD_TAB, 0, 0);
                }
                return 0;
            }

            /* Shortcut Rule Cards */
            if (id >= IDC_HK_BOX_BASE && id < IDC_HK_BOX_BASE + MAX_SHORTCUT_RULES && code == HN_CHANGED) {
                int idx = (int)(id - IDC_HK_BOX_BASE);
                if (idx >= 0 && idx < g_cardCtrlCount) {
                    wchar_t wacc[128] = L"";
                    GetWindowTextW(hCtrl, wacc, 128);
                    char acc[128] = "";
                    wide_to_utf8(wacc, acc, sizeof(acc));

                    settings_lock();
                    int rIdx = find_rule_index_by_id(g_cardCtrls[idx].rule_id);
                    if (rIdx >= 0) {
                        settings_copy_str(g_settings->shortcuts[rIdx].accelerator,
                                          sizeof(g_settings->shortcuts[rIdx].accelerator), acc);
                        if (!acc[0]) {
                            settings_copy_str(g_settings->shortcuts[rIdx].key,
                                              sizeof(g_settings->shortcuts[rIdx].key), "None");
                        }
                    }
                    settings_unlock();
                    settings_save_locked_snapshot();
                    hotkeys_reload();
                    update_card_status_label(&g_cardCtrls[idx]);
                    if (g_cardCtrls[idx].hStatusLabel) InvalidateRect(g_cardCtrls[idx].hStatusLabel, NULL, TRUE);
                }
                return 0;
            }

            if (id >= IDC_HK_CLEAR_BASE && id < IDC_HK_CLEAR_BASE + MAX_SHORTCUT_RULES && code == BN_CLICKED) {
                int idx = (int)(id - IDC_HK_CLEAR_BASE);
                if (idx >= 0 && idx < g_cardCtrlCount) {
                    if (g_cardCtrls[idx].hHotkeyBox) SetWindowTextW(g_cardCtrls[idx].hHotkeyBox, L"");
                    settings_lock();
                    int rIdx = find_rule_index_by_id(g_cardCtrls[idx].rule_id);
                    if (rIdx >= 0) {
                        g_settings->shortcuts[rIdx].accelerator[0] = '\0';
                        strncpy(g_settings->shortcuts[rIdx].key, "None", sizeof(g_settings->shortcuts[rIdx].key) - 1);
                    }
                    settings_unlock();
                    settings_save_locked_snapshot();
                    hotkeys_reload();
                    update_card_status_label(&g_cardCtrls[idx]);
                    if (g_cardCtrls[idx].hStatusLabel) InvalidateRect(g_cardCtrls[idx].hStatusLabel, NULL, TRUE);
                }
                return 0;
            }

            if (id >= IDC_HK_DELETE_BASE && id < IDC_HK_DELETE_BASE + MAX_SHORTCUT_RULES && code == BN_CLICKED) {
                int idx = (int)(id - IDC_HK_DELETE_BASE);
                if (idx >= 0 && idx < g_cardCtrlCount) {
                    flush_dirty_page_edits();
                    const char *rid = g_cardCtrls[idx].rule_id;
                    settings_lock();
                    for (int k = 0; k < g_settings->shortcut_count; k++) {
                        if (strcmp(g_settings->shortcuts[k].id, rid) == 0) {
                            memmove(&g_settings->shortcuts[k], &g_settings->shortcuts[k + 1],
                                    sizeof(BrightnessShortcutRule) * (size_t)(g_settings->shortcut_count - k - 1));
                            g_settings->shortcut_count--;
                            break;
                        }
                    }
                    settings_unlock();
                    settings_save_locked_snapshot();
                    hotkeys_reload();
                    PostMessageW(g_hSettingsWnd, WM_APP_UI_REBUILD_TAB, 0, 0);
                }
                return 0;
            }

            if (id >= IDC_HK_TARGET_BASE && id < IDC_HK_TARGET_BASE + MAX_SHORTCUT_RULES && code == CBN_SELCHANGE) {
                int idx = (int)(id - IDC_HK_TARGET_BASE);
                if (g_cardCtrls && idx >= 0 && idx < g_cardCtrlCount) {
                    int sel = (int)SendMessageW(hCtrl, CB_GETCURSEL, 0, 0);
                    if (sel >= 0 && sel < g_cardCtrls[idx].target_count) {
                        const char *tid = get_card_target_id(&g_cardCtrls[idx], sel);
                        settings_lock();
                        int rIdx = find_rule_index_by_id(g_cardCtrls[idx].rule_id);
                        if (rIdx >= 0) {
                            settings_copy_str(g_settings->shortcuts[rIdx].target_monitor_id,
                                              sizeof(g_settings->shortcuts[rIdx].target_monitor_id),
                                              tid);
                        }
                        settings_unlock();
                        settings_save_locked_snapshot();
                        hotkeys_reload();
                    }
                }
                return 0;
            }

            if (id >= IDC_HK_FEATURE_BASE && id < IDC_HK_FEATURE_BASE + MAX_SHORTCUT_RULES && code == CBN_SELCHANGE) {
                int idx = (int)(id - IDC_HK_FEATURE_BASE);
                if (idx >= 0 && idx < g_cardCtrlCount) {
                    flush_dirty_page_edits();
                    int sel = (int)SendMessageW(hCtrl, CB_GETCURSEL, 0, 0);
                    if (sel >= 0 && sel <= 4) {
                        settings_lock();
                        int rIdx = find_rule_index_by_id(g_cardCtrls[idx].rule_id);
                        if (rIdx >= 0) {
                            BrightnessShortcutRule *r = &g_settings->shortcuts[rIdx];
                            r->feature = (DdcFeatureType)sel;
                            if (r->feature == DDC_FEATURE_POWER_MODE) {
                                if (r->action != SHORTCUT_SET_TO && r->action != SHORTCUT_TOGGLE) {
                                    r->action = SHORTCUT_SET_TO;
                                }
                                if (r->value < 1 || r->value > 5) r->value = 4;
                            } else if (r->feature == DDC_FEATURE_INPUT_SOURCE) {
                                r->action = SHORTCUT_SET_TO;
                                if (r->value < 1 || r->value > 255) r->value = 0x0F;
                            } else {
                                if (r->action == SHORTCUT_TOGGLE) r->action = SHORTCUT_SET_TO;
                                if (r->action != SHORTCUT_SET_TO && r->value < 1) r->value = 5;
                                if (r->value > 100) r->value = 100;
                            }
                        }
                        settings_unlock();
                        settings_save_locked_snapshot();
                        hotkeys_reload();
                        PostMessageW(g_hSettingsWnd, WM_APP_UI_REBUILD_TAB, 0, 0);
                    }
                }
                return 0;
            }

            if (id >= IDC_HK_ACTION_BASE && id < IDC_HK_ACTION_BASE + MAX_SHORTCUT_RULES && code == CBN_SELCHANGE) {
                int idx = (int)(id - IDC_HK_ACTION_BASE);
                if (idx >= 0 && idx < g_cardCtrlCount) {
                    int sel = (int)SendMessageW(hCtrl, CB_GETCURSEL, 0, 0);
                    settings_lock();
                    int rIdx = find_rule_index_by_id(g_cardCtrls[idx].rule_id);
                    bool rebuild = false;
                    bool isPower = false;
                    bool enablePowerCombo = false;
                    bool updateRange = false;
                    int newMinRange = 1;
                    if (rIdx >= 0) {
                        BrightnessShortcutRule *r = &g_settings->shortcuts[rIdx];
                        if (r->feature == DDC_FEATURE_POWER_MODE) {
                            isPower = true;
                            r->action = (sel == 1) ? SHORTCUT_TOGGLE : SHORTCUT_SET_TO;
                            enablePowerCombo = (r->action == SHORTCUT_SET_TO);
                        } else if (sel >= 0 && sel <= 2) {
                            r->action = (ShortcutAction)sel;
                            if (r->action != SHORTCUT_SET_TO && r->value < 1) {
                                r->value = 1;
                                rebuild = true;
                            }
                            updateRange = true;
                            newMinRange = (r->action == SHORTCUT_SET_TO) ? 0 : 1;
                        }
                    }
                    settings_unlock();
                    if (isPower && g_cardCtrls[idx].hPowerCombo) {
                        EnableWindow(g_cardCtrls[idx].hPowerCombo, enablePowerCombo ? TRUE : FALSE);
                    } else if (updateRange && g_cardCtrls[idx].hUpDown) {
                        g_suppressEvents = true;
                        SendMessageW(g_cardCtrls[idx].hUpDown, UDM_SETRANGE32, newMinRange, 100);
                        g_suppressEvents = false;
                    }
                    settings_save_locked_snapshot();
                    hotkeys_reload();
                    if (rebuild) {
                        flush_dirty_page_edits();
                        PostMessageW(g_hSettingsWnd, WM_APP_UI_REBUILD_TAB, 0, 0);
                    }
                }
                return 0;
            }

            if (id >= IDC_HK_VAL_BASE && id < IDC_HK_VAL_BASE + MAX_SHORTCUT_RULES && code == EN_CHANGE) {
                int idx = (int)(id - IDC_HK_VAL_BASE);
                if (g_cardCtrls && idx >= 0 && idx < g_cardCtrlCount) {
                    wchar_t numBuf[16] = L"";
                    GetWindowTextW(hCtrl, numBuf, 16);
                    int v = _wtoi(numBuf);
                    settings_lock();
                    int rIdx = find_rule_index_by_id(g_cardCtrls[idx].rule_id);
                    if (rIdx >= 0) {
                        int minV = (g_settings->shortcuts[rIdx].action == SHORTCUT_SET_TO) ? 0 : 1;
                        if (v < minV) v = minV;
                        if (v > 100) v = 100;
                        g_settings->shortcuts[rIdx].value = v;
                    }
                    settings_unlock();
                    g_dirtyHkVal = true;
                    SetTimer(hwnd, IDT_HK_VAL_SAVE, 300, NULL);
                }
                return 0;
            }
            if (id >= IDC_HK_VAL_BASE && id < IDC_HK_VAL_BASE + MAX_SHORTCUT_RULES && code == EN_KILLFOCUS) {
                int idx = (int)(id - IDC_HK_VAL_BASE);
                if (g_cardCtrls && idx >= 0 && idx < g_cardCtrlCount && hCtrl) {
                    int savedVal = -1;
                    settings_lock();
                    int rIdx = find_rule_index_by_id(g_cardCtrls[idx].rule_id);
                    if (rIdx >= 0) savedVal = g_settings->shortcuts[rIdx].value;
                    settings_unlock();
                    if (savedVal >= 0) {
                        wchar_t curTxt[16] = L"", normTxt[16] = L"";
                        GetWindowTextW(hCtrl, curTxt, 16);
                        swprintf(normTxt, 16, L"%d", savedVal);
                        if (wcscmp(curTxt, normTxt) != 0) {
                            g_suppressEvents = true;
                            SetWindowTextW(hCtrl, normTxt);
                            g_suppressEvents = false;
                        }
                    }
                }
                KillTimer(hwnd, IDT_HK_VAL_SAVE);
                if (g_dirtyHkVal) {
                    g_dirtyHkVal = false;
                    settings_save_locked_snapshot();
                    hotkeys_reload();
                }
                return 0;
            }

            if (id >= IDC_HK_POWER_BASE && id < IDC_HK_POWER_BASE + MAX_SHORTCUT_RULES && code == CBN_SELCHANGE) {
                int idx = (int)(id - IDC_HK_POWER_BASE);
                if (idx >= 0 && idx < g_cardCtrlCount) {
                    int sel = (int)SendMessageW(hCtrl, CB_GETCURSEL, 0, 0);
                    int numPresets = (int)(sizeof(g_hkInputPresets) / sizeof(g_hkInputPresets[0]));
                    bool showCustom = false;
                    bool isInput = false;
                    int customVal = 15;
                    settings_lock();
                    int rIdx = find_rule_index_by_id(g_cardCtrls[idx].rule_id);
                    if (rIdx >= 0) {
                        BrightnessShortcutRule *r = &g_settings->shortcuts[rIdx];
                        if (r->feature == DDC_FEATURE_INPUT_SOURCE) {
                            isInput = true;
                            if (sel >= 0 && sel < numPresets) {
                                r->value = g_hkInputPresets[sel].code;
                            } else if (sel == numPresets) {
                                showCustom = true;
                                if (r->value < 1 || r->value > 255) r->value = 15;
                                customVal = r->value;
                            }
                        } else if (sel >= 0 && sel <= 4) {
                            r->value = sel + 1;
                        }
                    }
                    settings_unlock();
                    if (isInput && g_cardCtrls[idx].hInputCustomEdit) {
                        ShowWindow(g_cardCtrls[idx].hInputCustomEdit, showCustom ? SW_SHOW : SW_HIDE);
                        if (showCustom) {
                            wchar_t cBuf[16];
                            swprintf(cBuf, 16, L"%d", customVal);
                            g_suppressEvents = true;
                            SetWindowTextW(g_cardCtrls[idx].hInputCustomEdit, cBuf);
                            g_suppressEvents = false;
                            SetFocus(g_cardCtrls[idx].hInputCustomEdit);
                        }
                    }
                    settings_save_locked_snapshot();
                    hotkeys_reload();
                }
                return 0;
            }

            if (id >= IDC_HK_INPUT_CUSTOM_BASE && id < IDC_HK_INPUT_CUSTOM_BASE + MAX_SHORTCUT_RULES && code == EN_CHANGE) {
                int idx = (int)(id - IDC_HK_INPUT_CUSTOM_BASE);
                if (g_cardCtrls && idx >= 0 && idx < g_cardCtrlCount) {
                    wchar_t numBuf[16] = L"";
                    GetWindowTextW(hCtrl, numBuf, 16);
                    int v = _wtoi(numBuf);
                    if (v < 1) v = 1;
                    if (v > 255) v = 255;
                    settings_lock();
                    int rIdx = find_rule_index_by_id(g_cardCtrls[idx].rule_id);
                    if (rIdx >= 0) g_settings->shortcuts[rIdx].value = v;
                    settings_unlock();
                    g_dirtyHkVal = true;
                    SetTimer(hwnd, IDT_HK_VAL_SAVE, 300, NULL);
                }
                return 0;
            }
            if (id >= IDC_HK_INPUT_CUSTOM_BASE && id < IDC_HK_INPUT_CUSTOM_BASE + MAX_SHORTCUT_RULES && code == EN_KILLFOCUS) {
                int idx = (int)(id - IDC_HK_INPUT_CUSTOM_BASE);
                if (g_cardCtrls && idx >= 0 && idx < g_cardCtrlCount && hCtrl) {
                    int savedVal = 15;
                    settings_lock();
                    int rIdx = find_rule_index_by_id(g_cardCtrls[idx].rule_id);
                    if (rIdx >= 0) savedVal = g_settings->shortcuts[rIdx].value;
                    settings_unlock();
                    wchar_t curTxt[16] = L"", normTxt[16] = L"";
                    GetWindowTextW(hCtrl, curTxt, 16);
                    swprintf(normTxt, 16, L"%d", savedVal);
                    if (wcscmp(curTxt, normTxt) != 0) {
                        g_suppressEvents = true;
                        SetWindowTextW(hCtrl, normTxt);
                        g_suppressEvents = false;
                    }
                }
                KillTimer(hwnd, IDT_HK_VAL_SAVE);
                if (g_dirtyHkVal) {
                    g_dirtyHkVal = false;
                    settings_save_locked_snapshot();
                    hotkeys_reload();
                }
                return 0;
            }

            if (id >= IDC_HK_UNIT_BASE && id < IDC_HK_UNIT_BASE + MAX_SHORTCUT_RULES && code == CBN_SELCHANGE) {
                int idx = (int)(id - IDC_HK_UNIT_BASE);
                if (idx >= 0 && idx < g_cardCtrlCount) {
                    int sel = (int)SendMessageW(hCtrl, CB_GETCURSEL, 0, 0);
                    settings_lock();
                    int rIdx = find_rule_index_by_id(g_cardCtrls[idx].rule_id);
                    if (rIdx >= 0) {
                        settings_copy_str(g_settings->shortcuts[rIdx].unit,
                                          sizeof(g_settings->shortcuts[rIdx].unit),
                                          (sel == 1) ? "pts" : "%");
                    }
                    settings_unlock();
                    settings_save_locked_snapshot();
                }
                return 0;
            }

            /* Schedules & Idle Tab */
            if (id == IDC_IDLE_ENABLE && code == BN_CLICKED) {
                bool chk = (SendMessageW(hCtrl, BM_GETCHECK, 0, 0) == BST_CHECKED);
                settings_lock();
                g_settings->idle_dim_enabled = chk;
                settings_unlock();
                sync_idle_ui_enabled(chk);
                settings_save_locked_snapshot();
                if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_SYNC_TIMER, 0, 0);
                return 0;
            }
            if (id == IDC_IDLE_TIME_EDIT && code == EN_CHANGE) {
                g_dirtyIdle = true;
                SetTimer(hwnd, IDT_IDLE_SAVE, 350, NULL);
                return 0;
            }
            if (id == IDC_IDLE_TIME_EDIT && code == EN_KILLFOCUS) {
                KillTimer(hwnd, IDT_IDLE_SAVE);
                g_dirtyIdle = false;
                save_pending_idle_settings(true);
                return 0;
            }
            if (id == IDC_IDLE_UNIT_COMBO && code == CBN_SELCHANGE) {
                int sel = (int)SendMessageW(hCtrl, CB_GETCURSEL, 0, 0);
                bool toSec = (sel == 1);
                settings_lock();
                int curSec = g_settings->idle_dim_timeout_sec;
                settings_unlock();
                int disp = toSec ? curSec : ((curSec + 59) / 60);
                if (toSec) {
                    if (disp < 10) disp = 10;
                    if (disp > 86400) disp = 86400;
                } else {
                    if (disp < 1) disp = 1;
                    if (disp > 1440) disp = 1440;
                }
                int newSec = toSec ? disp : (disp * 60);
                settings_lock();
                g_settings->idle_dim_timeout_sec = newSec;
                settings_unlock();
                g_suppressEvents = true;
                if (g_hIdleTimeUd) {
                    SendMessageW(g_hIdleTimeUd, UDM_SETRANGE32, toSec ? 10 : 1, toSec ? 86400 : 1440);
                    SendMessageW(g_hIdleTimeUd, UDM_SETPOS32, 0, disp);
                }
                g_suppressEvents = false;
                settings_save_locked_snapshot();
                if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_SYNC_TIMER, 0, 0);
                return 0;
            }
            if (id == IDC_SCHED_ENABLE && code == BN_CLICKED) {
                bool chk = (SendMessageW(hCtrl, BM_GETCHECK, 0, 0) == BST_CHECKED);
                settings_lock();
                g_settings->schedules_enabled = chk;
                settings_unlock();
                settings_save_locked_snapshot();
                if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_SYNC_TIMER, 0, 0);
                return 0;
            }
            if (id == IDC_SCHED_ADD && code == BN_CLICKED) {
                flush_dirty_page_edits();
                bool added = false;
                settings_lock();
                if (g_settings->schedule_count < MAX_SCHEDULE_RULES) {
                    BrightnessScheduleRule *sr = &g_settings->schedules[g_settings->schedule_count++];
                    memset(sr, 0, sizeof(*sr));
                    settings_generate_guid(sr->id, sizeof(sr->id));
                    sr->enabled = true;
                    sr->hour = 22;
                    sr->minute = 0;
                    sr->brightness = 30;
                    settings_copy_str(sr->target_monitor_id, sizeof(sr->target_monitor_id), "ALL");
                    sr->effect_action = SCHED_EFFECT_NONE;
                    added = true;
                }
                settings_unlock();
                if (added) {
                    settings_save_locked_snapshot();
                    if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_SYNC_TIMER, 0, 0);
                    PostMessageW(g_hSettingsWnd, WM_APP_UI_REBUILD_TAB, 0, 0);
                }
                return 0;
            }
            if (id >= IDC_SCHED_EN_BASE && id < IDC_SCHED_EN_BASE + MAX_SCHEDULE_RULES && code == BN_CLICKED) {
                int idx = (int)(id - IDC_SCHED_EN_BASE);
                if (g_schedCtrls && idx >= 0 && idx < g_schedCtrlCount) {
                    bool chk = (SendMessageW(hCtrl, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    settings_lock();
                    int sIdx = find_sched_index_by_id(g_schedCtrls[idx].rule_id);
                    if (sIdx >= 0) g_settings->schedules[sIdx].enabled = chk;
                    settings_unlock();
                    settings_save_locked_snapshot();
                    if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_SYNC_TIMER, 0, 0);
                }
                return 0;
            }
            if (id >= IDC_SCHED_DEL_BASE && id < IDC_SCHED_DEL_BASE + MAX_SCHEDULE_RULES && code == BN_CLICKED) {
                int idx = (int)(id - IDC_SCHED_DEL_BASE);
                if (g_schedCtrls && idx >= 0 && idx < g_schedCtrlCount) {
                    flush_dirty_page_edits();
                    const char *rid = g_schedCtrls[idx].rule_id;
                    settings_lock();
                    for (int k = 0; k < g_settings->schedule_count; k++) {
                        if (strcmp(g_settings->schedules[k].id, rid) == 0) {
                            memmove(&g_settings->schedules[k], &g_settings->schedules[k + 1],
                                    sizeof(BrightnessScheduleRule) * (size_t)(g_settings->schedule_count - k - 1));
                            g_settings->schedule_count--;
                            break;
                        }
                    }
                    settings_unlock();
                    settings_save_locked_snapshot();
                    if (g_hDaemonWnd) PostMessageW(g_hDaemonWnd, WM_APP_SYNC_TIMER, 0, 0);
                    PostMessageW(g_hSettingsWnd, WM_APP_UI_REBUILD_TAB, 0, 0);
                }
                return 0;
            }
            if (((id >= IDC_SCHED_HR_BASE && id < IDC_SCHED_HR_BASE + MAX_SCHEDULE_RULES) ||
                 (id >= IDC_SCHED_MIN_BASE && id < IDC_SCHED_MIN_BASE + MAX_SCHEDULE_RULES) ||
                 (id >= IDC_SCHED_BRI_BASE && id < IDC_SCHED_BRI_BASE + MAX_SCHEDULE_RULES)) && code == EN_CHANGE) {
                g_dirtySched = true;
                SetTimer(hwnd, IDT_SCHED_SAVE, 350, NULL);
                return 0;
            }
            if (((id >= IDC_SCHED_HR_BASE && id < IDC_SCHED_HR_BASE + MAX_SCHEDULE_RULES) ||
                 (id >= IDC_SCHED_MIN_BASE && id < IDC_SCHED_MIN_BASE + MAX_SCHEDULE_RULES) ||
                 (id >= IDC_SCHED_BRI_BASE && id < IDC_SCHED_BRI_BASE + MAX_SCHEDULE_RULES)) && code == EN_KILLFOCUS) {
                KillTimer(hwnd, IDT_SCHED_SAVE);
                g_dirtySched = false;
                save_pending_schedule_edits(true);
                return 0;
            }
            if (id >= IDC_SCHED_TGT_BASE && id < IDC_SCHED_TGT_BASE + MAX_SCHEDULE_RULES && code == CBN_SELCHANGE) {
                int idx = (int)(id - IDC_SCHED_TGT_BASE);
                if (g_schedCtrls && idx >= 0 && idx < g_schedCtrlCount) {
                    int sel = (int)SendMessageW(hCtrl, CB_GETCURSEL, 0, 0);
                    if (sel >= 0 && sel < g_schedCtrls[idx].target_count) {
                        const char *tid = "ALL";
                        if (g_sharedTargetIds && sel < g_sharedTargetCount) tid = g_sharedTargetIds[sel];
                        else if (g_schedCtrls[idx].extra_target_id[0]) tid = g_schedCtrls[idx].extra_target_id;
                        settings_lock();
                        int sIdx = find_sched_index_by_id(g_schedCtrls[idx].rule_id);
                        if (sIdx >= 0) {
                            settings_copy_str(g_settings->schedules[sIdx].target_monitor_id,
                                              sizeof(g_settings->schedules[sIdx].target_monitor_id), tid);
                        }
                        settings_unlock();
                        settings_save_locked_snapshot();
                    }
                }
                return 0;
            }
            if (id >= IDC_SCHED_FX_BASE && id < IDC_SCHED_FX_BASE + MAX_SCHEDULE_RULES && code == CBN_SELCHANGE) {
                int idx = (int)(id - IDC_SCHED_FX_BASE);
                if (g_schedCtrls && idx >= 0 && idx < g_schedCtrlCount) {
                    int sel = (int)SendMessageW(hCtrl, CB_GETCURSEL, 0, 0);
                    if (sel >= 0 && sel < g_schedCtrls[idx].effect_count) {
                        settings_lock();
                        int sIdx = find_sched_index_by_id(g_schedCtrls[idx].rule_id);
                        if (sIdx >= 0) {
                            g_settings->schedules[sIdx].effect_action = (ScheduleEffectAction)g_schedCtrls[idx].effect_actions[sel];
                            settings_copy_str(g_settings->schedules[sIdx].effect_name,
                                              sizeof(g_settings->schedules[sIdx].effect_name),
                                              g_schedCtrls[idx].effect_names[sel]);
                        }
                        settings_unlock();
                        settings_save_locked_snapshot();
                    }
                }
                return 0;
            }

            /* Import / Export Tab */
            if (id == IDC_IMP_EXPORT_BTN && code == BN_CLICKED) {
                SYSTEMTIME st;
                GetLocalTime(&st);
                wchar_t filePath[MAX_PATH];
                swprintf(filePath, MAX_PATH, L"SmartTaskbar_Preferences_%04d-%02d-%02d.json",
                         st.wYear, st.wMonth, st.wDay);

                if (run_file_dialog(g_hSettingsWnd, true, filePath, MAX_PATH)) {
                    if (!g_hSettingsWnd || !IsWindow(g_hSettingsWnd) || !g_hDaemonWnd || !IsWindow(g_hDaemonWnd)) return 0;
                    settings_lock();
                    AppSettings *snap = settings_alloc_copy(g_settings);
                    settings_unlock();
                    bool exported = (snap && settings_export_to_file(snap, filePath));
                    free(snap);
                    if (exported) {
                        g_impStatusIsError = false;
                        swprintf(g_impStatusText, 512, L"Exported preferences to:\n%ls", filePath);
                        if (g_hImpStatusLabel && IsWindow(g_hImpStatusLabel)) {
                            SetWindowTextW(g_hImpStatusLabel, g_impStatusText);
                            InvalidateRect(g_hImpStatusLabel, NULL, TRUE);
                        }
                    } else {
                        g_impStatusIsError = true;
                        wcsncpy(g_impStatusText, L"Failed to export preferences file.", 511);
                        g_impStatusText[511] = L'\0';
                        if (g_hImpStatusLabel && IsWindow(g_hImpStatusLabel)) {
                            SetWindowTextW(g_hImpStatusLabel, g_impStatusText);
                            InvalidateRect(g_hImpStatusLabel, NULL, TRUE);
                        }
                        MessageBoxW(g_hSettingsWnd, L"Could not write the exported preferences file.", L"Export Error", MB_OK | MB_ICONERROR);
                    }
                }
                return 0;
            }

            if (id == IDC_IMP_IMPORT_BTN && code == BN_CLICKED) {
                wchar_t filePath[MAX_PATH] = L"";
                if (run_file_dialog(g_hSettingsWnd, false, filePath, MAX_PATH)) {
                    if (!g_hSettingsWnd || !IsWindow(g_hSettingsWnd) || !g_hDaemonWnd || !IsWindow(g_hDaemonWnd)) return 0;
                    AppSettings *imported = (AppSettings *)malloc(sizeof(AppSettings));
                    if (!imported) return 0;
                    char errA[256] = "";
                    if (!settings_import_from_file(filePath, imported, errA, sizeof(errA))) {
                        free(imported);
                        wchar_t errW[256];
                        utf8_to_wide(errA[0] ? errA : "Invalid preferences file.", errW, 256);
                        g_impStatusIsError = true;
                        swprintf(g_impStatusText, 512, L"Import failed: %ls", errW);
                        if (g_hImpStatusLabel) {
                            SetWindowTextW(g_hImpStatusLabel, g_impStatusText);
                            InvalidateRect(g_hImpStatusLabel, NULL, TRUE);
                        }
                        MessageBoxW(g_hSettingsWnd, errW, L"Import Failed", MB_OK | MB_ICONWARNING);
                        return 0;
                    }

                    settings_lock();
                    if (strncmp(imported->last_update_check, "0001-", 5) == 0 &&
                        strncmp(g_settings->last_update_check, "0001-", 5) != 0) {
                        settings_copy_str(imported->last_update_check, sizeof(imported->last_update_check),
                                          g_settings->last_update_check);
                    }
                    *g_settings = *imported;
                    settings_unlock();

                    settings_save(imported);
                    apply_full_settings_snapshot(imported);
                    free(imported);

                    g_impStatusIsError = false;
                    swprintf(g_impStatusText, 512, L"Imported and applied preferences from:\n%ls", filePath);
                    if (g_hImpStatusLabel) {
                        SetWindowTextW(g_hImpStatusLabel, g_impStatusText);
                        InvalidateRect(g_hImpStatusLabel, NULL, TRUE);
                    }
                    MessageBoxW(g_hSettingsWnd, L"Preferences imported and applied successfully.", L"Import Complete", MB_OK | MB_ICONINFORMATION);
                }
                return 0;
            }

            if (id == IDC_IMP_OPEN_DIR && code == BN_CLICKED) {
                wchar_t path[MAX_PATH] = L"";
                if (settings_get_path(path, MAX_PATH)) {
                    wchar_t *slash = wcsrchr(path, L'\\');
                    if (slash) *slash = L'\0';
                    ShellExecuteW(NULL, L"open", path, NULL, NULL, SW_SHOWNORMAL);
                }
                return 0;
            }

            if (id == IDC_IMP_RESET_BTN && code == BN_CLICKED) {
                int ans = MessageBoxW(g_hSettingsWnd,
                                      L"Reset all SmartTaskbar++ settings, custom color matrices, and hotkeys back to defaults?",
                                      L"Reset Preferences", MB_YESNO | MB_ICONWARNING);
                if (!g_hSettingsWnd || !IsWindow(g_hSettingsWnd) || !g_hDaemonWnd || !IsWindow(g_hDaemonWnd)) return 0;
                if (ans == IDYES) {
                    AppSettings *snap = (AppSettings *)malloc(sizeof(AppSettings));
                    if (!snap) return 0;
                    settings_lock();
                    settings_get_default(g_settings);
                    *snap = *g_settings;
                    settings_unlock();

                    settings_save(snap);
                    apply_full_settings_snapshot(snap);
                    free(snap);

                    g_impStatusIsError = false;
                    wcsncpy(g_impStatusText, L"All preferences reset to defaults.", 511);
                    g_impStatusText[511] = L'\0';
                    if (g_hImpStatusLabel) {
                        SetWindowTextW(g_hImpStatusLabel, g_impStatusText);
                        InvalidateRect(g_hImpStatusLabel, NULL, TRUE);
                    }
                }
                return 0;
            }
            break;
        }
    }
    return DefWindowProcW(hwnd, uMsg, wParam, lParam);
}

/* ================= Settings Frame Window Procedure ================= */

static int hit_test_tab_bar(HWND hwnd, POINT pt) {
    int barH = ui_dip(44, g_dpi);
    if (pt.y < 0 || pt.y >= barH) return -1;
    RECT rc;
    GetClientRect(hwnd, &rc);
    int w = rc.right - rc.left;
    int padL = ui_dip(12, g_dpi);
    int tabW = (w - padL * 2) / NUM_SETTINGS_TABS;
    if (tabW < ui_dip(86, g_dpi)) tabW = ui_dip(86, g_dpi);
    if (tabW > ui_dip(132, g_dpi)) tabW = ui_dip(132, g_dpi);
    int idx = (pt.x - padL) / tabW;
    if (pt.x >= padL && idx >= 0 && idx < NUM_SETTINGS_TABS) {
        return idx;
    }
    return -1;
}

static void draw_tab_bar(HWND hwnd, HDC targetDC) {
    RECT rc;
    GetClientRect(hwnd, &rc);
    int w = rc.right - rc.left;
    int barH = ui_dip(44, g_dpi);
    if (w <= 0 || barH <= 0) return;

    HDC hdc = CreateCompatibleDC(targetDC);
    HBITMAP hbm = CreateCompatibleBitmap(targetDC, w, barH);
    if (!hdc || !hbm) {
        if (hdc) DeleteDC(hdc);
        if (hbm) DeleteObject(hbm);
        hdc = targetDC;
    }
    HBITMAP oldBm = (hdc != targetDC) ? (HBITMAP)SelectObject(hdc, hbm) : NULL;

    RECT barRect = { 0, 0, w, barH };
    FillRect(hdc, &barRect, g_brTabBar);

    int padL = ui_dip(12, g_dpi);
    int tabW = (w - padL * 2) / NUM_SETTINGS_TABS;
    if (tabW < ui_dip(86, g_dpi)) tabW = ui_dip(86, g_dpi);
    if (tabW > ui_dip(132, g_dpi)) tabW = ui_dip(132, g_dpi);
    int indH = ui_dip(3, g_dpi);

    SetBkMode(hdc, TRANSPARENT);
    HFONT oldF = g_fTab ? (HFONT)SelectObject(hdc, g_fTab) : NULL;

    bool showUpdDot = false;
    if (g_settings && updater_has_available_update()) {
        settings_lock();
        showUpdDot = g_settings->show_update_badge;
        settings_unlock();
    }

    for (int i = 0; i < NUM_SETTINGS_TABS; i++) {
        RECT tr = { padL + i * tabW, 0, padL + (i + 1) * tabW, barH - 1 };
        if (i == g_activeTab) {
            FillRect(hdc, &tr, g_brPage);
            RECT ind = { tr.left + ui_dip(12, g_dpi), barH - indH, tr.right - ui_dip(12, g_dpi), barH };
            HBRUSH hAcc = CreateSolidBrush(RGB(0, 103, 192));
            FillRect(hdc, &ind, hAcc);
            DeleteObject(hAcc);
            SetTextColor(hdc, RGB(0, 90, 175));
        } else if (i == g_hoveredTab) {
            HBRUSH hHov = CreateSolidBrush(RGB(233, 236, 241));
            FillRect(hdc, &tr, hHov);
            DeleteObject(hHov);
            SetTextColor(hdc, RGB(25, 25, 25));
        } else {
            SetTextColor(hdc, RGB(80, 85, 95));
        }
        DrawTextW(hdc, g_tabTitles[i], -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        if (i == 7 && showUpdDot) {
            SIZE textSz = { 0, 0 };
            GetTextExtentPoint32W(hdc, g_tabTitles[i], (int)wcslen(g_tabTitles[i]), &textSz);
            int dotD = ui_dip(7, g_dpi);
            int dotX = (tr.left + tr.right) / 2 + textSz.cx / 2 + ui_dip(4, g_dpi);
            int dotY = (tr.top + tr.bottom) / 2 - textSz.cy / 2 - ui_dip(1, g_dpi);
            if (dotX + dotD > tr.right - ui_dip(4, g_dpi)) {
                dotX = tr.right - dotD - ui_dip(4, g_dpi);
            }
            if (dotY < tr.top + ui_dip(4, g_dpi)) {
                dotY = tr.top + ui_dip(4, g_dpi);
            }
            HBRUSH hDotBr = CreateSolidBrush(RGB(224, 48, 48));
            HPEN hDotPen = CreatePen(PS_SOLID, 1, RGB(224, 48, 48));
            HBRUSH oldB = (HBRUSH)SelectObject(hdc, hDotBr);
            HPEN oldDotP = (HPEN)SelectObject(hdc, hDotPen);
            Ellipse(hdc, dotX, dotY, dotX + dotD, dotY + dotD);
            SelectObject(hdc, oldDotP);
            SelectObject(hdc, oldB);
            DeleteObject(hDotPen);
            DeleteObject(hDotBr);
        }
    }

    if (oldF) SelectObject(hdc, oldF);

    HPEN hLinePen = CreatePen(PS_SOLID, 1, RGB(222, 226, 232));
    HPEN oldP = (HPEN)SelectObject(hdc, hLinePen);
    MoveToEx(hdc, 0, barH - 1, NULL);
    LineTo(hdc, w, barH - 1);
    SelectObject(hdc, oldP);
    DeleteObject(hLinePen);

    if (hdc != targetDC) {
        BitBlt(targetDC, 0, 0, w, barH, hdc, 0, 0, SRCCOPY);
        SelectObject(hdc, oldBm);
        DeleteObject(hbm);
        DeleteDC(hdc);
    }
}

static void resize_page_child(HWND hwnd) {
    if (!g_hPageWnd) return;
    RECT rc;
    GetClientRect(hwnd, &rc);
    int barH = ui_dip(44, g_dpi);
    int w = rc.right - rc.left;
    int h = (rc.bottom - rc.top) - barH;
    if (h < 1) h = 1;
    SetWindowPos(g_hPageWnd, NULL, 0, barH, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
    update_scrollbar();
}

static LRESULT CALLBACK SettingsWndProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam) {
    switch (uMsg) {
        case WM_CREATE: {
            g_monCtrls = (MonRowCtrls *)calloc(MAX_KNOWN_MONITORS, sizeof(MonRowCtrls));
            g_cardCtrls = (HotkeyCardCtrls *)calloc(MAX_SHORTCUT_RULES, sizeof(HotkeyCardCtrls));
            g_cardRects = (PaintedCardRect *)calloc(MAX_SHORTCUT_RULES + MAX_KNOWN_MONITORS + MAX_SOLAR_SCHEDULE_RULES + MAX_TRAY_ICONS, sizeof(PaintedCardRect));
            g_sharedTargetIds = (char (*)[128])calloc(MAX_KNOWN_MONITORS + 1, sizeof(*g_sharedTargetIds));
            if (!g_monCtrls || !g_cardCtrls || !g_cardRects || !g_sharedTargetIds) {
                free(g_monCtrls);        g_monCtrls = NULL;
                free(g_cardCtrls);       g_cardCtrls = NULL;
                free(g_cardRects);       g_cardRects = NULL;
                free(g_sharedTargetIds); g_sharedTargetIds = NULL;
                return -1;
            }

            g_dpi = ui_get_window_dpi(hwnd);
            create_ui_fonts(g_dpi);
            g_brPage = CreateSolidBrush(RGB(255, 255, 255));
            g_brCard = CreateSolidBrush(RGB(252, 253, 254));
            g_brCardAlt = CreateSolidBrush(RGB(238, 240, 244));
            g_brTabBar = CreateSolidBrush(RGB(243, 244, 246));

            ui_apply_dwm_window_theme(hwnd, false);

            RECT rc;
            GetClientRect(hwnd, &rc);
            int barH = ui_dip(44, g_dpi);
            g_hPageWnd = CreateWindowExW(
                0, PAGE_WND_CLASS, L"",
                WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_VSCROLL,
                0, barH, rc.right - rc.left, (rc.bottom - rc.top) - barH,
                hwnd, NULL, g_hInstance, NULL
            );
            if (!g_hPageWnd) {
                free(g_monCtrls);        g_monCtrls = NULL;
                free(g_cardCtrls);       g_cardCtrls = NULL;
                free(g_cardRects);       g_cardRects = NULL;
                free(g_sharedTargetIds); g_sharedTargetIds = NULL;
                free_ui_resources();
                return -1;
            }

            rebuild_current_page(true);
            return 0;
        }

        case WM_GETMINMAXINFO: {
            MINMAXINFO *mmi = (MINMAXINFO *)lParam;
            mmi->ptMinTrackSize.x = ui_dip(640, g_dpi);
            mmi->ptMinTrackSize.y = ui_dip(480, g_dpi);
            return 0;
        }

        case WM_SIZE:
            resize_page_child(hwnd);
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;

        case WM_DPICHANGED: {
            flush_dirty_page_edits();
            destroy_all_page_children();
            g_scrollY = 0;
            g_contentHeight = 0;
            UINT newDpi = HIWORD(wParam);
            if (newDpi > 0) g_dpi = newDpi;
            /* Destroy child controls BEFORE deleting/recreating GDI fonts */
            create_ui_fonts(g_dpi);
            RECT *prc = (RECT *)lParam;
            SetWindowPos(hwnd, NULL, prc->left, prc->top,
                         prc->right - prc->left, prc->bottom - prc->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            rebuild_current_page(true);
            return 0;
        }

        case WM_MOUSEMOVE: {
            if (!g_tabTracking) {
                TRACKMOUSEEVENT tme;
                memset(&tme, 0, sizeof(tme));
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd;
                TrackMouseEvent(&tme);
                g_tabTracking = true;
            }
            POINT pt = { (short)LOWORD(lParam), (short)HIWORD(lParam) };
            int idx = hit_test_tab_bar(hwnd, pt);
            if (idx != g_hoveredTab) {
                g_hoveredTab = idx;
                RECT barRc;
                GetClientRect(hwnd, &barRc);
                barRc.bottom = ui_dip(44, g_dpi);
                InvalidateRect(hwnd, &barRc, FALSE);
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            g_tabTracking = false;
            g_tabPressed = -1;
            if (g_hoveredTab != -1) {
                g_hoveredTab = -1;
                RECT barRc;
                GetClientRect(hwnd, &barRc);
                barRc.bottom = ui_dip(44, g_dpi);
                InvalidateRect(hwnd, &barRc, FALSE);
            }
            return 0;

        case WM_LBUTTONDOWN: {
            POINT pt = { (short)LOWORD(lParam), (short)HIWORD(lParam) };
            g_tabPressed = hit_test_tab_bar(hwnd, pt);
            return 0;
        }

        case WM_LBUTTONUP: {
            POINT pt = { (short)LOWORD(lParam), (short)HIWORD(lParam) };
            int idx = hit_test_tab_bar(hwnd, pt);
            int pressed = g_tabPressed;
            g_tabPressed = -1;
            if (idx >= 0 && idx == pressed && idx != g_activeTab) {
                flush_dirty_page_edits();
                g_activeTab = idx;
                RECT barRc;
                GetClientRect(hwnd, &barRc);
                barRc.bottom = ui_dip(44, g_dpi);
                InvalidateRect(hwnd, &barRc, FALSE);
                rebuild_current_page(true);
            }
            return 0;
        }

        case WM_APP_UI_REBUILD_TAB:
            rebuild_current_page(false);
            return 0;

        case WM_MOUSEWHEEL: {
            if (g_hPageWnd) {
                SendMessageW(g_hPageWnd, WM_MOUSEWHEEL, wParam, lParam);
                return 0;
            }
            break;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            draw_tab_bar(hwnd, hdc);
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_CLOSE:
            flush_dirty_page_edits();
            hotkeys_suspend(false);
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            if (g_hPageWnd) {
                destroy_all_page_children();
                DestroyWindow(g_hPageWnd);
                g_hPageWnd = NULL;
            }
            g_tabTracking = false;
            g_hoveredTab = -1;
            g_tabPressed = -1;
            free(g_monCtrls);        g_monCtrls = NULL;
            free(g_cardCtrls);       g_cardCtrls = NULL;
            free(g_cardRects);       g_cardRects = NULL;
            free(g_sharedTargetIds); g_sharedTargetIds = NULL;
            g_sharedTargetCount = 0;
            free_ui_resources();
            g_hSettingsWnd = NULL;
            SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
            return 0;
    }

    return DefWindowProcW(hwnd, uMsg, wParam, lParam);
}

/* ================= Public API ================= */

void settings_ui_init(HINSTANCE hInstance, HWND hDaemonWnd, AppSettings *settings) {
    g_hInstance = hInstance;
    g_hDaemonWnd = hDaemonWnd;
    g_settings = settings;

    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = SettingsWndProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = SETTINGS_WND_CLASS;
    wc.hIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(IDI_LOGO_WHITE));
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    RegisterClassExW(&wc);

    WNDCLASSEXW wcp;
    memset(&wcp, 0, sizeof(wcp));
    wcp.cbSize = sizeof(wcp);
    wcp.lpfnWndProc = PageWndProc;
    wcp.hInstance = hInstance;
    wcp.lpszClassName = PAGE_WND_CLASS;
    wcp.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    RegisterClassExW(&wcp);

    WNDCLASSEXW wch;
    memset(&wch, 0, sizeof(wch));
    wch.cbSize = sizeof(wch);
    wch.lpfnWndProc = HotkeyBoxWndProc;
    wch.hInstance = hInstance;
    wch.lpszClassName = HOTKEYBOX_CLASS;
    wch.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_HAND);
    RegisterClassExW(&wch);
}

void settings_ui_cleanup(void) {
    if (g_hSettingsWnd && IsWindow(g_hSettingsWnd)) {
        DestroyWindow(g_hSettingsWnd);
        g_hSettingsWnd = NULL;
    }
    UnregisterClassW(HOTKEYBOX_CLASS, g_hInstance);
    UnregisterClassW(PAGE_WND_CLASS, g_hInstance);
    UnregisterClassW(SETTINGS_WND_CLASS, g_hInstance);
}

void settings_ui_show(HWND hDaemonWnd) {
    ensure_common_controls();
    if (hDaemonWnd) g_hDaemonWnd = hDaemonWnd;

    if (g_hSettingsWnd && IsWindow(g_hSettingsWnd)) {
        ShowWindow(g_hSettingsWnd, IsIconic(g_hSettingsWnd) ? SW_RESTORE : SW_SHOW);
        AllowSetForegroundWindow(ASFW_ANY);
        SetForegroundWindow(g_hSettingsWnd);
        return;
    }

    POINT pt = { 0, 0 };
    GetCursorPos(&pt);
    HMONITOR hMon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(hMon, &mi)) {
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &mi.rcWork, 0);
    }

    UINT dpi = ui_get_monitor_dpi(hMon);
    int w = ui_dip(760, dpi);
    int h = ui_dip(600, dpi);
    int workW = mi.rcWork.right - mi.rcWork.left;
    int workH = mi.rcWork.bottom - mi.rcWork.top;
    if (workW > 0 && w > workW) w = workW;
    if (workH > 0 && h > workH) h = workH;
    int x = mi.rcWork.left + (workW - w) / 2;
    int y = mi.rcWork.top + (workH - h) / 2;
    if (x < mi.rcWork.left) x = mi.rcWork.left;
    if (y < mi.rcWork.top) y = mi.rcWork.top;

    g_hSettingsWnd = CreateWindowExW(
        0,
        SETTINGS_WND_CLASS,
        L"SmartTaskbar++ Settings",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        x, y, w, h,
        NULL, NULL, g_hInstance, NULL
    );

    if (g_hSettingsWnd) {
        ShowWindow(g_hSettingsWnd, SW_SHOWNORMAL);
        UpdateWindow(g_hSettingsWnd);
        AllowSetForegroundWindow(ASFW_ANY);
        SetForegroundWindow(g_hSettingsWnd);
    }
    daemon_log("settings_ui_show: hwnd=%p dpi=%u", (void*)g_hSettingsWnd, dpi);
}

void settings_ui_show_tab(HWND hDaemonWnd, int tab_index) {
    if (tab_index < 0) tab_index = 0;
    if (tab_index >= NUM_SETTINGS_TABS) tab_index = NUM_SETTINGS_TABS - 1;

    if (!g_hSettingsWnd || !IsWindow(g_hSettingsWnd)) {
        g_activeTab = tab_index;
        settings_ui_show(hDaemonWnd);
        return;
    }

    if (g_activeTab != tab_index) {
        flush_dirty_page_edits();
        g_activeTab = tab_index;
        RECT barRc;
        GetClientRect(g_hSettingsWnd, &barRc);
        barRc.bottom = ui_dip(44, g_dpi);
        InvalidateRect(g_hSettingsWnd, &barRc, FALSE);
        rebuild_current_page(true);
    }
    settings_ui_show(hDaemonWnd);
}

HWND settings_ui_get_hwnd(void) {
    return g_hSettingsWnd;
}

void settings_ui_refresh(void) {
    if (!g_hSettingsWnd || !IsWindow(g_hSettingsWnd) || !g_settings) return;

    settings_lock();
    AppSettings *s = settings_alloc_copy(g_settings);
    settings_unlock();
    if (!s) return;

    g_suppressEvents = true;

    if (g_activeTab == 0) {
        if (g_hAutoModeCheck) SendMessageW(g_hAutoModeCheck, BM_SETCHECK, s->auto_mode == AUTO_MODE_AUTO ? BST_CHECKED : BST_UNCHECKED, 0);
        if (g_hPerMonCheck) SendMessageW(g_hPerMonCheck, BM_SETCHECK, s->per_monitor_autohide ? BST_CHECKED : BST_UNCHECKED, 0);
        if (g_hGenFilterModeCombo) SendMessageW(g_hGenFilterModeCombo, CB_SETCURSEL, (WPARAM)s->taskbar_filter_mode, 0);
        BOOL fEn = (s->taskbar_filter_mode != 0) ? TRUE : FALSE;
        if (g_hGenFilterList) {
            SendMessageW(g_hGenFilterList, LB_RESETCONTENT, 0, 0);
            for (int i = 0; i < s->taskbar_filter_count && i < MAX_TASKBAR_FILTER_APPS; i++) {
                if (!s->taskbar_filter_apps[i][0]) continue;
                wchar_t wname[64] = L"";
                utf8_to_wide(s->taskbar_filter_apps[i], wname, 64);
                SendMessageW(g_hGenFilterList, LB_ADDSTRING, 0, (LPARAM)wname);
            }
            EnableWindow(g_hGenFilterList, fEn);
        }
        if (g_hGenFilterEdit) EnableWindow(g_hGenFilterEdit, fEn);
        if (g_hGenFilterAddBtn) EnableWindow(g_hGenFilterAddBtn, fEn);
        if (g_hGenFilterRemoveBtn) EnableWindow(g_hGenFilterRemoveBtn, fEn);
        if (g_hFullscreenCheck) SendMessageW(g_hFullscreenCheck, BM_SETCHECK, s->hide_taskbar_when_fullscreen ? BST_CHECKED : BST_UNCHECKED, 0);
        if (g_hShowExitCheck) SendMessageW(g_hShowExitCheck, BM_SETCHECK, s->show_taskbar_when_exit ? BST_CHECKED : BST_UNCHECKED, 0);
        if (g_hStartupCheck) SendMessageW(g_hStartupCheck, BM_SETCHECK, s->start_on_login ? BST_CHECKED : BST_UNCHECKED, 0);
        if (g_hDisableLargeCheck) SendMessageW(g_hDisableLargeCheck, BM_SETCHECK, !s->disable_large_screen_override ? BST_CHECKED : BST_UNCHECKED, 0);
        select_click_combo(g_hClickCombo, s->click_action);
        select_click_combo(g_hRightClickCombo, s->right_click_action);
        if (g_hDetectCombo) SendMessageW(g_hDetectCombo, CB_SETCURSEL, (WPARAM)(s->detection_mode == SCREEN_DETECTION_ANY ? 1 : 0), 0);
        int tVal = (int)s->large_screen_threshold;
        if (tVal < 10) tVal = 10;
        if (tVal > 85) tVal = 85;
        if (g_hThreshSlider) SendMessageW(g_hThreshSlider, TBM_SETPOS, TRUE, (LPARAM)tVal);
        if (g_hThreshLabel) {
            wchar_t tbuf[64];
            swprintf(tbuf, 64, L"Threshold: %d\"", tVal);
            SetWindowTextW(g_hThreshLabel, tbuf);
        }
        sync_large_screen_ui_controls(s->disable_large_screen_override, tVal, s->detection_mode);
    } else if (g_activeTab == 1) {
        if (g_hClrEnableCheck) SendMessageW(g_hClrEnableCheck, BM_SETCHECK, s->is_negative_enabled ? BST_CHECKED : BST_UNCHECKED, 0);
        if (g_hClrSmoothCheck) SendMessageW(g_hClrSmoothCheck, BM_SETCHECK, s->smooth_transitions ? BST_CHECKED : BST_UNCHECKED, 0);
        if (g_hClrSmoothMsEdit) {
            wchar_t msBuf[16];
            swprintf(msBuf, 16, L"%d", s->smooth_transition_ms);
            SetWindowTextW(g_hClrSmoothMsEdit, msBuf);
            EnableWindow(g_hClrSmoothMsEdit, s->smooth_transitions ? TRUE : FALSE);
        }
        if (g_hClrTempCheck) SendMessageW(g_hClrTempCheck, BM_SETCHECK, s->color_temp_enabled ? BST_CHECKED : BST_UNCHECKED, 0);
        if (g_hClrTempSlider) {
            SendMessageW(g_hClrTempSlider, TBM_SETPOS, TRUE, s->color_temp_kelvin);
            EnableWindow(g_hClrTempSlider, s->color_temp_enabled ? TRUE : FALSE);
        }
        if (g_hClrTempLabel) {
            wchar_t kbuf[24];
            swprintf(kbuf, 24, L"%dK", s->color_temp_kelvin);
            SetWindowTextW(g_hClrTempLabel, kbuf);
        }
        if (s->custom_matrix_count != g_clrCachedCustomCount) {
            PostMessageW(g_hSettingsWnd, WM_APP_UI_REBUILD_TAB, 0, 0);
        } else if (g_hClrThemeList) {
            int builtinCount = mag_get_builtin_count();
            int targetSel = -1;
            int targetCustom = -1;
            for (int i = 0; i < builtinCount; i++) {
                const char *bname = mag_get_builtin_name(i);
                if (bname && _stricmp(s->active_color_effect, bname) == 0) {
                    targetSel = i;
                    break;
                }
            }
            if (targetSel < 0) {
                for (int i = 0; i < s->custom_matrix_count && i < MAX_CUSTOM_MATRICES; i++) {
                    if (_stricmp(s->active_color_effect, s->custom_matrices[i].name) == 0) {
                        targetSel = builtinCount + i;
                        targetCustom = i;
                        break;
                    }
                }
            }
            int curSel = (int)SendMessageW(g_hClrThemeList, LB_GETCURSEL, 0, 0);
            if (targetSel >= 0 && targetSel != curSel) {
                SendMessageW(g_hClrThemeList, LB_SETCURSEL, (WPARAM)targetSel, 0);
                MAGCOLOREFFECT fx;
                mag_get_matrix_for_settings(s->active_color_effect, s, &fx);
                populate_matrix_editor(s->active_color_effect, targetCustom, &fx);
            }
        }
    } else if (g_activeTab == 2) {
        if (g_hClrPauseList) {
            SendMessageW(g_hClrPauseList, LB_RESETCONTENT, 0, 0);
            for (int i = 0; i < s->pause_app_count && i < MAX_PAUSE_APPS; i++) {
                wchar_t pw[64];
                utf8_to_wide(s->pause_apps[i], pw, 64);
                SendMessageW(g_hClrPauseList, LB_ADDSTRING, 0, (LPARAM)pw);
            }
        }
    } else if (g_activeTab == 3) {
        HWND hFocus = GetFocus();
        bool editing = false;
        if (hFocus && g_hPageWnd && IsChild(g_hPageWnd, hFocus)) {
            wchar_t cls[64];
            if (GetClassNameW(hFocus, cls, 64) > 0 &&
                (_wcsicmp(cls, L"Edit") == 0 || wcscmp(cls, HOTKEYBOX_CLASS) == 0)) {
                editing = true;
            }
        }

        KnownMonitorView *known = (KnownMonitorView *)calloc(MAX_KNOWN_MONITORS, sizeof(KnownMonitorView));
        int knownCount = known ? brightness_get_known_monitors(known, MAX_KNOWN_MONITORS) : g_monCtrlCount;
        bool monsChanged = (knownCount != g_monCtrlCount);
        for (int i = 0; !monsChanged && known && i < knownCount; i++) {
            if (!g_monCtrls ||
                _stricmp(g_monCtrls[i].hardware_id, known[i].hardware_id) != 0 ||
                g_monCtrls[i].is_connected != known[i].is_connected ||
                g_monCtrls[i].supports_brightness != known[i].supports_brightness) {
                monsChanged = true;
            }
        }
        if (!editing && (monsChanged || s->shortcut_count != g_briCachedRuleCount)) {
            PostMessageW(g_hSettingsWnd, WM_APP_UI_REBUILD_TAB, 0, 0);
        } else {
            HWND hUnit = GetDlgItem(g_hPageWnd, IDC_BRI_UNIT_COMBO);
            if (hUnit) SendMessageW(hUnit, CB_SETCURSEL, s->use_points_for_brightness ? 1 : 0, 0);
            if (g_hBriLinkCheck) SendMessageW(g_hBriLinkCheck, BM_SETCHECK, s->link_brightness ? BST_CHECKED : BST_UNCHECKED, 0);
            if (g_hBriClampCombo) SendMessageW(g_hBriClampCombo, CB_SETCURSEL, s->scale_clamped_brightness ? 1 : 0, 0);
            for (int i = 0; known && i < knownCount && i < g_monCtrlCount && g_monCtrls; i++) {
                if (g_monCtrls[i].is_connected && g_monCtrls[i].supports_brightness &&
                    _stricmp(g_monCtrls[i].hardware_id, known[i].hardware_id) == 0) {
                    int uiVal = brightness_hw_to_ui(known[i].current_brightness,
                                                    known[i].clamp_min, known[i].clamp_max,
                                                    s->scale_clamped_brightness);
                    if (g_monCtrls[i].hSlider && IsWindow(g_monCtrls[i].hSlider)) {
                        int cur = (int)SendMessageW(g_monCtrls[i].hSlider, TBM_GETPOS, 0, 0);
                        if (cur != uiVal) {
                            SendMessageW(g_monCtrls[i].hSlider, TBM_SETPOS, TRUE, uiVal);
                        }
                    }
                    if (g_monCtrls[i].hValLabel && IsWindow(g_monCtrls[i].hValLabel)) {
                        wchar_t vbuf[32];
                        ui_format_brightness_text(uiVal, s->use_points_for_brightness, vbuf, 32);
                        SetWindowTextW(g_monCtrls[i].hValLabel, vbuf);
                    }
                }
            }
            for (int i = 0; i < g_cardCtrlCount && g_cardCtrls; i++) {
                update_card_status_label(&g_cardCtrls[i]);
                if (g_cardCtrls[i].hStatusLabel) InvalidateRect(g_cardCtrls[i].hStatusLabel, NULL, TRUE);
            }
        }
        free(known);
    } else if (g_activeTab == 4) {
        HWND hFocus = GetFocus();
        bool editing = false;
        if (hFocus && g_hPageWnd && IsChild(g_hPageWnd, hFocus)) {
            wchar_t cls[64];
            if (GetClassNameW(hFocus, cls, 64) > 0 && _wcsicmp(cls, L"Edit") == 0) {
                editing = true;
            }
        }
        if (!editing && s->schedule_count != g_schedCtrlCount) {
            PostMessageW(g_hSettingsWnd, WM_APP_UI_REBUILD_TAB, 0, 0);
        } else {
            if (g_hIdleEnableCheck) SendMessageW(g_hIdleEnableCheck, BM_SETCHECK, s->idle_dim_enabled ? BST_CHECKED : BST_UNCHECKED, 0);
            sync_idle_ui_enabled(s->idle_dim_enabled);
            if (g_hIdleLevelSlider) SendMessageW(g_hIdleLevelSlider, TBM_SETPOS, TRUE, s->idle_dim_level);
            if (g_hIdleLevelLabel) {
                wchar_t lbuf[16];
                swprintf(lbuf, 16, L"%d%%", s->idle_dim_level);
                SetWindowTextW(g_hIdleLevelLabel, lbuf);
            }
            if (g_hSchedEnableCheck) SendMessageW(g_hSchedEnableCheck, BM_SETCHECK, s->schedules_enabled ? BST_CHECKED : BST_UNCHECKED, 0);
        }
    } else if (g_activeTab == 5) {
        if (g_hSolEnableCheck) SendMessageW(g_hSolEnableCheck, BM_SETCHECK, s->solar_enabled ? BST_CHECKED : BST_UNCHECKED, 0);
        if (g_hSolCtrlBriCheck) SendMessageW(g_hSolCtrlBriCheck, BM_SETCHECK, s->solar_control_brightness ? BST_CHECKED : BST_UNCHECKED, 0);
        if (g_hSolCtrlKCheck) SendMessageW(g_hSolCtrlKCheck, BM_SETCHECK, s->solar_control_kelvin ? BST_CHECKED : BST_UNCHECKED, 0);
        sync_solar_ui_enabled(s->solar_enabled, s->solar_control_brightness, s->solar_control_kelvin);
        update_solar_times_label(s->solar_latitude, s->solar_longitude);
    } else if (g_activeTab == 6) {
        select_click_combo(g_hClickCombo, s->click_action);
        select_click_combo(g_hRightClickCombo, s->right_click_action);
        populate_color_effect_combo(g_hClickEffectCombo, s, s->click_effect);
        populate_color_effect_combo(g_hRightClickEffectCombo, s, s->right_click_effect);
    } else if (g_activeTab == 7) {
        if (g_hUpdAutoCheck) SendMessageW(g_hUpdAutoCheck, BM_SETCHECK, s->check_for_updates ? BST_CHECKED : BST_UNCHECKED, 0);
        if (g_hUpdShowNotify) {
            SendMessageW(g_hUpdShowNotify, BM_SETCHECK, s->show_update_notification ? BST_CHECKED : BST_UNCHECKED, 0);
            EnableWindow(g_hUpdShowNotify, s->check_for_updates ? TRUE : FALSE);
        }
        if (g_hUpdAutoInstall) {
            SendMessageW(g_hUpdAutoInstall, BM_SETCHECK, s->auto_install_updates ? BST_CHECKED : BST_UNCHECKED, 0);
            EnableWindow(g_hUpdAutoInstall, s->check_for_updates ? TRUE : FALSE);
        }
        if (g_hUpdShowBadge) SendMessageW(g_hUpdShowBadge, BM_SETCHECK, s->show_update_badge ? BST_CHECKED : BST_UNCHECKED, 0);
        if (g_hUpdPreCheck) SendMessageW(g_hUpdPreCheck, BM_SETCHECK, s->include_prereleases ? BST_CHECKED : BST_UNCHECKED, 0);
        if (g_hUpdFreqCombo) {
            SendMessageW(g_hUpdFreqCombo, CB_SETCURSEL, (WPARAM)s->update_frequency, 0);
            EnableWindow(g_hUpdFreqCombo, s->check_for_updates ? TRUE : FALSE);
        }
        if (g_hUpdLastLabel) {
            wchar_t lastBuf[128];
            format_last_check_text(s->last_update_check, lastBuf, 128);
            SetWindowTextW(g_hUpdLastLabel, lastBuf);
        }
    }

    free(s);
    g_suppressEvents = false;
}

void settings_ui_on_brightness_changed(const char *hardware_id, int brightness) {
    if (!g_hSettingsWnd || !IsWindow(g_hSettingsWnd) || g_activeTab != 2 || !hardware_id || !g_monCtrls) return;
    bool pts = false;
    bool scale_mode = false;
    if (g_settings) {
        settings_lock();
        pts = g_settings->use_points_for_brightness;
        scale_mode = g_settings->scale_clamped_brightness;
        settings_unlock();
    }

    for (int i = 0; i < g_monCtrlCount; i++) {
        bool idMatch = (_stricmp(g_monCtrls[i].hardware_id, hardware_id) == 0);
        if (!idMatch) {
            char resolvedRow[128] = "";
            if (brightness_resolve_monitor_id(g_monCtrls[i].hardware_id,
                                              resolvedRow, sizeof(resolvedRow)) &&
                _stricmp(resolvedRow, hardware_id) == 0) {
                idMatch = true;
            }
        }
        if (g_monCtrls[i].is_connected && idMatch) {
            int uiVal = brightness_hw_to_ui(brightness, g_monCtrls[i].clamp_min, g_monCtrls[i].clamp_max, scale_mode);
            if (g_monCtrls[i].hSlider && IsWindow(g_monCtrls[i].hSlider)) {
                int cur = (int)SendMessageW(g_monCtrls[i].hSlider, TBM_GETPOS, 0, 0);
                if (cur != uiVal) {
                    SendMessageW(g_monCtrls[i].hSlider, TBM_SETPOS, TRUE, uiVal);
                }
            }
            if (g_monCtrls[i].hValLabel && IsWindow(g_monCtrls[i].hValLabel)) {
                wchar_t vbuf[32];
                ui_format_brightness_text(uiVal, pts, vbuf, 32);
                SetWindowTextW(g_monCtrls[i].hValLabel, vbuf);
            }
            break;
        }
    }
}

void settings_ui_on_update_done(void) {
    if (!g_hSettingsWnd || !IsWindow(g_hSettingsWnd)) return;
    if (g_hUpdCheckBtn && IsWindow(g_hUpdCheckBtn)) {
        EnableWindow(g_hUpdCheckBtn, TRUE);
        SetWindowTextW(g_hUpdCheckBtn, L"Check for Updates Now");
    }
    if (g_hUpdLastLabel && IsWindow(g_hUpdLastLabel) && g_settings) {
        wchar_t lastBuf[128];
        settings_lock();
        format_last_check_text(g_settings->last_update_check, lastBuf, 128);
        settings_unlock();
        SetWindowTextW(g_hUpdLastLabel, lastBuf);
    }
}

void settings_ui_refresh_update_badge(void) {
    if (!g_hSettingsWnd || !IsWindow(g_hSettingsWnd)) return;
    RECT rc;
    GetClientRect(g_hSettingsWnd, &rc);
    rc.bottom = ui_dip(44, g_dpi);
    InvalidateRect(g_hSettingsWnd, &rc, FALSE);
}

int settings_ui_get_active_tab(void) {
    return g_activeTab;
}

bool settings_ui_is_dialog_message(MSG *msg) {
    if (!msg || !g_hSettingsWnd || !IsWindow(g_hSettingsWnd)) return false;

    HWND hFocus = GetFocus();
    if (hFocus) {
        wchar_t cls[64];
        if (GetClassNameW(hFocus, cls, 64) > 0 && wcscmp(cls, HOTKEYBOX_CLASS) == 0) {
            return false; /* Let HotkeyInputBox receive raw keys (Tab, Enter, Esc, Arrows, etc.) */
        }
    }

    if (msg->hwnd == g_hSettingsWnd || IsChild(g_hSettingsWnd, msg->hwnd)) {
        return IsDialogMessageW(g_hSettingsWnd, msg) != FALSE;
    }
    return false;
}
