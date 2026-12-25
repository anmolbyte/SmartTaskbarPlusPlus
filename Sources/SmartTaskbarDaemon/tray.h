#pragma once

#include <windows.h>
#include <stdbool.h>
#include "settings.h"

void tray_init(HWND hwnd, HINSTANCE hInstance);
void tray_cleanup(void);
void tray_update_icon(void);
void tray_sync_icons(const AppSettings *settings);
UINT tray_get_taskbar_restart_msg(void);
void tray_on_message(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam, AppSettings *settings);
void tray_launch_settings(HWND hwnd);
UINT tray_get_primary_uid(void);
bool tray_show_update_balloon(const wchar_t *title, const wchar_t *message);
