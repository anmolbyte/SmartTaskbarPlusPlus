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
bool updater_is_newer_version(const char *latest, const char *current);
bool updater_is_newer_version_ex(const char *latest, const char *current, bool allow_prerelease);
bool updater_should_check_now(const AppSettings *settings);
void updater_check_async(HWND hDaemonWnd, bool manual_check, AppSettings *settings);
void updater_handle_result(HWND hDaemonWnd, HWND hSettingsWnd, AppSettings *settings, UpdateCheckResult *res);
bool updater_has_unnotified_pending(void);
void updater_flush_pending(HWND hDaemonWnd, HWND hSettingsWnd, AppSettings *settings);
void updater_on_balloon_click(HWND hDaemonWnd, HWND hSettingsWnd, AppSettings *settings);
void updater_cleanup(void);
