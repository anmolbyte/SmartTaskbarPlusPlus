#pragma once

#include <windows.h>
#include <stdbool.h>
#include "settings.h"

void settings_ui_init(HINSTANCE hInstance, HWND hDaemonWnd, AppSettings *settings);
void settings_ui_cleanup(void);
void settings_ui_show(HWND hDaemonWnd);
void settings_ui_show_tab(HWND hDaemonWnd, int tab_index);
HWND settings_ui_get_hwnd(void);
int settings_ui_get_active_tab(void);
void settings_ui_refresh(void);
void settings_ui_on_brightness_changed(const char *hardware_id, int brightness);
void settings_ui_on_update_done(void);
void settings_ui_refresh_update_badge(void);
bool settings_ui_is_dialog_message(MSG *msg);
