#pragma once

#define IDI_LOGO_WHITE      101
#define IDI_LOGO_BLACK      102

// Menu command IDs
#define IDM_AUTO_MODE                   2001
#define IDM_HIDE_WHEN_FULLSCREEN        2002
#define IDM_SETTINGS                    2003
#define IDM_EXIT                        2004
#define IDM_ADJUST_BRIGHTNESS           2005
#define IDM_SCREEN_EFFECTS_SUBMENU      2006
#define IDM_LINK_BRIGHTNESS             2007

// Per-monitor flyout submenu commands
#define IDM_MON_INPUT_BASE              2300
#define IDM_MON_POWER_OFF               2340
#define IDM_MON_POWER_ON                2341
#define IDM_MON_SETTINGS                2342

// Screen effect toggle
#define IDM_EFFECT_TOGGLE               2100

// Individual effects
#define IDM_EFFECT_NEGATIVE             2101
#define IDM_EFFECT_GRAYSCALE            2102
#define IDM_EFFECT_SEPIA                2103
#define IDM_EFFECT_RED                  2104
#define IDM_EFFECT_HUESHIFT             2105
#define IDM_EFFECT_NEG_GRAYSCALE        2106
#define IDM_EFFECT_NEG_SEPIA            2107
#define IDM_EFFECT_NEG_RED              2108
#define IDM_EFFECT_NEG_HUESHIFT         2109
#define IDM_EFFECT_SMART_1              2110
#define IDM_EFFECT_SMART_2              2111
#define IDM_EFFECT_SMART_3              2112
#define IDM_EFFECT_SMART_4              2113
#define IDM_EFFECT_CUSTOM_BASE          2200

// Tray and daemon messages
#define WM_APP_TRAYMSG                  (WM_APP + 1)
#define WM_APP_RELOAD_SETTINGS          (WM_APP + 2)
#define WM_APP_SHOW_SETTINGS            (WM_APP + 3)
#define WM_APP_SHOW_FLYOUT              (WM_APP + 5)
#define WM_APP_UPDATE_RESULT            (WM_APP + 6)
#define WM_APP_SYNC_TIMER               (WM_APP + 7)
#define WM_APP_UPDATE_BALLOON_CLICK     (WM_APP + 8)
#define WM_APP_SHOW_SETTINGS_TAB        (WM_APP + 9)
#define WM_APP_APPLY_COLOR_EFFECT       (WM_APP + 10)
#define WM_APP_UPDATE_INSTALL_DONE      (WM_APP + 11)
#define WM_APP_EXT_BRIGHTNESS_CHANGED   (WM_APP + 12)
