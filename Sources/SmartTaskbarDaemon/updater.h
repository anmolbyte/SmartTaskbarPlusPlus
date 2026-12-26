#pragma once

#include <windows.h>
#include <stdbool.h>
#include <stddef.h>
#include "settings.h"

typedef struct {
    bool manual_check;
    bool success;
    bool update_available;
    bool is_installer;
    char latest_version[32];
    char body[1024];
    char download_url[512];
    char expected_sha256[65];
    char release_page_url[512];
    wchar_t error_msg[256];
} UpdateCheckResult;

typedef struct {
    bool download_ok;
    bool is_installer;
    char version[32];
    char release_page_url[512];
    wchar_t temp_path[MAX_PATH];
    wchar_t error_msg[384];
} UpdateInstallResult;

bool updater_is_checking(void);
bool updater_is_installing(void);
bool updater_is_newer_version(const char *latest, const char *current);
bool updater_is_newer_version_ex(const char *latest, const char *current, bool allow_prerelease);
bool updater_parse_sha256_digest(const char *digest, char out_hex[65]);
bool updater_is_allowed_download_url(const char *url);
bool updater_is_installed_mode(void);
bool updater_select_asset(const char *const *asset_names, size_t count, bool installed_mode,
                          int *out_index, bool *out_is_installer);
bool updater_should_check_now(const AppSettings *settings);
bool updater_ms_until_next_check(const AppSettings *settings, ULONGLONG *out_ms);
void updater_check_async(HWND hDaemonWnd, bool manual_check, AppSettings *settings);
void updater_handle_result(HWND hDaemonWnd, HWND hSettingsWnd, AppSettings *settings, UpdateCheckResult *res);
void updater_handle_install_result(HWND hDaemonWnd, HWND hSettingsWnd, UpdateInstallResult *res);
bool updater_has_unnotified_pending(void);
bool updater_has_available_update(void);
void updater_flush_pending(HWND hDaemonWnd, HWND hSettingsWnd, AppSettings *settings);
void updater_on_balloon_click(HWND hDaemonWnd, HWND hSettingsWnd, AppSettings *settings);
int updater_consume_reopen_settings_tab(void);
void updater_cleanup_leftovers(void);
void updater_cleanup(void);
