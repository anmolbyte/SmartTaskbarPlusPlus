#pragma once

#include <windows.h>
#include <stdbool.h>
#include "settings.h"

void flyout_init(HINSTANCE hInstance, HWND hDaemonWnd, AppSettings *settings);
void flyout_cleanup(void);
void flyout_show(HWND hTrayWnd, UINT icon_uid);
void flyout_hide(void);
void flyout_toggle(HWND hTrayWnd, UINT icon_uid);
void flyout_update_values(void);
bool flyout_is_visible(void);
bool flyout_consume_recent_dismiss(ULONGLONG window_ms);
