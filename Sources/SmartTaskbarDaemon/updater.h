#pragma once

#include <windows.h>
#include <stdbool.h>
#include "settings.h"

typedef struct {
    bool manual_check;
    bool success;
    bool update_available;
    char latest_version[32];
    char body[1024];
    char download_url[512];
    wchar_t error_msg[256];
} UpdateCheckResult;

bool updater_is_checking(void);
bool updater_should_check_now(const AppSettings *settings);
void updater_check_async(HWND hDaemonWnd, bool manual_check, AppSettings *settings);
void updater_handle_result(HWND hDaemonWnd, HWND hSettingsWnd, AppSettings *settings, UpdateCheckResult *res);
