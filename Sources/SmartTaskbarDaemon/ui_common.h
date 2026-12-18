#pragma once

#define WIN32_LEAN_AND_MEAN
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <windows.h>
#include <stdbool.h>

bool ui_is_system_light_theme(void);
bool ui_is_apps_light_theme(void);
UINT ui_get_monitor_dpi(HMONITOR hMon);
UINT ui_get_window_dpi(HWND hwnd);
int ui_dip(int px, UINT dpi);
void ui_apply_dwm_popup_style(HWND hwnd, bool is_dark);
void ui_apply_dwm_window_theme(HWND hwnd, bool is_dark);
void ui_format_brightness_text(int val, bool use_points, wchar_t *buf, size_t max_chars);

/* Subclasses a TRACKBAR_CLASSW control so clicking anywhere on the bar jumps
   immediately to that value and supports smooth click-and-drag. Does NOT touch GWLP_USERDATA. */
void ui_attach_jump_slider(HWND hTrack);

/* Subclasses a child control so mouse wheel scrolls its parent page instead of
   changing the control's value while hovered/focused. Set allow_when_dropped for COMBOBOX. */
void ui_disable_wheel_scroll(HWND hwnd, bool allow_when_dropped);
