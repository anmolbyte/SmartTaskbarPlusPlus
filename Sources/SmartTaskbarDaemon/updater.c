#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "updater.h"
#include "json_util.h"
#include "resource.h"
#include "taskbar_engine.h"
#include "tray.h"

void daemon_log(const char *fmt, ...);
void settings_ui_on_update_done(void);

static volatile LONG g_isChecking = 0;
static UpdateCheckResult *g_pendingUpdate = NULL;
static char g_balloonNotifiedVer[32] = "";
static bool g_promptOpen = false;

typedef struct {
    HWND hNotifyWnd;
    bool manual_check;
    bool include_prereleases;
} UpdateThreadCtx;

static const char *skip_v_prefix(const char *ver) {
    if (!ver) return "";
    if (*ver == 'v' || *ver == 'V') return ver + 1;
    return ver;
}

static bool parse_semver_ex(const char *ver, int parts[4], bool *out_prerelease) {
    for (int i = 0; i < 4; i++) parts[i] = 0;
    if (out_prerelease) *out_prerelease = false;
    if (!ver || !*ver) return false;

    const char *p = skip_v_prefix(ver);
    if (*p < '0' || *p > '9') return false;

    int idx = 0;
    while (*p && idx < 4) {
        if (*p < '0' || *p > '9') return false;
        long val = 0;
        while (*p >= '0' && *p <= '9') {
            val = val * 10 + (*p - '0');
            if (val > 1000000L) val = 1000000L;
            p++;
        }
        parts[idx++] = (int)val;

        if (*p == '.') {
            p++;
            if (*p < '0' || *p > '9') return false;
        } else if (*p == '-') {
            if (out_prerelease) *out_prerelease = true;
            return true;
        } else if (*p == '+' || *p == '\0') {
            return true;
        } else {
            return false;
        }
    }

    if (*p == '-') {
        if (out_prerelease) *out_prerelease = true;
        return true;
    }
    return (*p == '\0' || *p == '+');
}

bool updater_is_newer_version_ex(const char *latest, const char *current, bool allow_prerelease) {
    int lp[4], cp[4];
    bool l_pre = false, c_pre = false;
    if (!parse_semver_ex(latest, lp, &l_pre)) return false;
    if (l_pre && !allow_prerelease) return false;
    if (!parse_semver_ex(current, cp, &c_pre)) return false;

    for (int i = 0; i < 4; i++) {
        if (lp[i] != cp[i]) return lp[i] > cp[i];
    }
    if (c_pre && !l_pre) return true;
    if (l_pre && c_pre) {
        const char *ls = strchr(latest, '-');
        const char *cs = strchr(current, '-');
        if (ls && cs) return _stricmp(ls, cs) > 0;
    }
    return false;
}

bool updater_is_newer_version(const char *latest, const char *current) {
    return updater_is_newer_version_ex(latest, current, false);
}

static bool ends_with_ci(const char *s, const char *suffix) {
    if (!s || !suffix) return false;
    size_t slen = strlen(s);
    size_t flen = strlen(suffix);
    if (slen < flen) return false;
    return _stricmp(s + (slen - flen), suffix) == 0;
}

static void copy_utf8_trunc(char *dst, size_t max_len, const char *src) {
    if (!dst || max_len == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t slen = strlen(src);
    if (slen < max_len) {
        memcpy(dst, src, slen + 1);
        return;
    }
    size_t cut = max_len - 1;
    while (cut > 0 && ((unsigned char)src[cut] & 0xC0) == 0x80) {
        cut--;
    }
    if (cut > 0) memcpy(dst, src, cut);
    dst[cut] = '\0';
}

typedef HINTERNET (WINAPI *pfnWinHttpOpen)(LPCWSTR, DWORD, LPCWSTR, LPCWSTR, DWORD);
typedef BOOL      (WINAPI *pfnWinHttpSetTimeouts)(HINTERNET, int, int, int, int);
typedef HINTERNET (WINAPI *pfnWinHttpConnect)(HINTERNET, LPCWSTR, INTERNET_PORT, DWORD);
typedef HINTERNET (WINAPI *pfnWinHttpOpenRequest)(HINTERNET, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR *, DWORD);
typedef BOOL      (WINAPI *pfnWinHttpSendRequest)(HINTERNET, LPCWSTR, DWORD, LPVOID, DWORD, DWORD, DWORD_PTR);
typedef BOOL      (WINAPI *pfnWinHttpReceiveResponse)(HINTERNET, LPVOID);
typedef BOOL      (WINAPI *pfnWinHttpQueryHeaders)(HINTERNET, DWORD, LPCWSTR, LPVOID, LPDWORD, LPDWORD);
typedef BOOL      (WINAPI *pfnWinHttpQueryDataAvailable)(HINTERNET, LPDWORD);
typedef BOOL      (WINAPI *pfnWinHttpReadData)(HINTERNET, LPVOID, DWORD, LPDWORD);
typedef BOOL      (WINAPI *pfnWinHttpCloseHandle)(HINTERNET);

static volatile LONG g_abortUpdate = 0;
static HANDLE g_hUpdateThread = NULL;

static DWORD WINAPI UpdateWorkerThread(LPVOID lpParam) {
    UpdateThreadCtx *ctx = (UpdateThreadCtx *)lpParam;
    HWND hNotify = ctx->hNotifyWnd;
    bool manual = ctx->manual_check;
    bool include_pre = ctx->include_prereleases;
    free(ctx);

    UpdateCheckResult *res = (UpdateCheckResult *)calloc(1, sizeof(UpdateCheckResult));
    if (!res) {
        InterlockedExchange(&g_isChecking, 0);
        return 0;
    }
    res->manual_check = manual;

    pfnWinHttpCloseHandle fnClose = NULL;
    HINTERNET hSession = NULL;
    HINTERNET hConnect = NULL;
    HINTERNET hRequest = NULL;

    HMODULE hWinHttp = LoadLibraryW(L"winhttp.dll");
    if (!hWinHttp) {
        swprintf(res->error_msg, 256, L"Failed to load winhttp.dll (error %lu).", GetLastError());
        goto done;
    }

    pfnWinHttpOpen               fnOpen       = (pfnWinHttpOpen)(void *)GetProcAddress(hWinHttp, "WinHttpOpen");
    pfnWinHttpSetTimeouts        fnTimeouts   = (pfnWinHttpSetTimeouts)(void *)GetProcAddress(hWinHttp, "WinHttpSetTimeouts");
    pfnWinHttpConnect            fnConnect    = (pfnWinHttpConnect)(void *)GetProcAddress(hWinHttp, "WinHttpConnect");
    pfnWinHttpOpenRequest        fnOpenReq    = (pfnWinHttpOpenRequest)(void *)GetProcAddress(hWinHttp, "WinHttpOpenRequest");
    pfnWinHttpSendRequest        fnSendReq    = (pfnWinHttpSendRequest)(void *)GetProcAddress(hWinHttp, "WinHttpSendRequest");
    pfnWinHttpReceiveResponse    fnRecvResp   = (pfnWinHttpReceiveResponse)(void *)GetProcAddress(hWinHttp, "WinHttpReceiveResponse");
    pfnWinHttpQueryHeaders       fnQueryHdr   = (pfnWinHttpQueryHeaders)(void *)GetProcAddress(hWinHttp, "WinHttpQueryHeaders");
    pfnWinHttpQueryDataAvailable fnQueryAvail = (pfnWinHttpQueryDataAvailable)(void *)GetProcAddress(hWinHttp, "WinHttpQueryDataAvailable");
    pfnWinHttpReadData           fnReadData   = (pfnWinHttpReadData)(void *)GetProcAddress(hWinHttp, "WinHttpReadData");
    fnClose                                   = (pfnWinHttpCloseHandle)(void *)GetProcAddress(hWinHttp, "WinHttpCloseHandle");

    if (!fnOpen || !fnTimeouts || !fnConnect || !fnOpenReq || !fnSendReq ||
        !fnRecvResp || !fnQueryHdr || !fnQueryAvail || !fnReadData || !fnClose) {
        swprintf(res->error_msg, 256, L"Required WinHTTP exports were not found.");
        goto done;
    }

    if (InterlockedCompareExchange(&g_abortUpdate, 0, 0) != 0) goto done;

    hSession = fnOpen(L"SmartTaskbar-App",
                      WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                      WINHTTP_NO_PROXY_NAME,
                      WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) {
        swprintf(res->error_msg, 256, L"WinHttpOpen failed (error %lu).", GetLastError());
        goto done;
    }

    fnTimeouts(hSession, 3000, 3000, 3000, 5000);
    if (InterlockedCompareExchange(&g_abortUpdate, 0, 0) != 0) goto done;

    hConnect = fnConnect(hSession, L"api.github.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!hConnect) {
        swprintf(res->error_msg, 256, L"Could not connect to GitHub (error %lu).", GetLastError());
        goto done;
    }

    if (InterlockedCompareExchange(&g_abortUpdate, 0, 0) != 0) goto done;

    const wchar_t *api_path = include_pre
        ? L"/repos/anmolbyte/SmartTaskbarPlusPlus/releases?per_page=1"
        : L"/repos/anmolbyte/SmartTaskbarPlusPlus/releases/latest";

    hRequest = fnOpenReq(hConnect, L"GET",
                         api_path,
                         NULL, WINHTTP_NO_REFERER,
                         WINHTTP_DEFAULT_ACCEPT_TYPES,
                         WINHTTP_FLAG_SECURE);
    if (!hRequest) {
        swprintf(res->error_msg, 256, L"WinHttpOpenRequest failed (error %lu).", GetLastError());
        goto done;
    }

    if (InterlockedCompareExchange(&g_abortUpdate, 0, 0) != 0) goto done;

    BOOL ok = fnSendReq(hRequest,
                        L"Accept: application/vnd.github+json\r\n",
                        (DWORD)-1L,
                        WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
    if (ok && InterlockedCompareExchange(&g_abortUpdate, 0, 0) == 0) {
        ok = fnRecvResp(hRequest, NULL);
    }

    DWORD statusCode = 0;
    DWORD statusSize = sizeof(statusCode);
    if (ok) {
        fnQueryHdr(hRequest,
                   WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                   WINHTTP_HEADER_NAME_BY_INDEX,
                   &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX);
    }

    if (!ok || statusCode < 200 || statusCode >= 300) {
        if (!ok) {
            swprintf(res->error_msg, 256, L"Failed to contact GitHub Releases (error %lu).", GetLastError());
        } else {
            swprintf(res->error_msg, 256, L"GitHub API returned HTTP %lu.", statusCode);
        }
        goto done;
    }

    const size_t MAX_UPDATE_JSON = 512 * 1024;
    size_t cap = 4096;
    size_t total = 0;
    char *json_buf = (char *)malloc(cap);
    if (json_buf) {
        DWORD dwSize = 0;
        while (InterlockedCompareExchange(&g_abortUpdate, 0, 0) == 0 &&
               fnQueryAvail(hRequest, &dwSize) && dwSize > 0) {
            if (total >= MAX_UPDATE_JSON - 1 || (size_t)dwSize > (MAX_UPDATE_JSON - 1 - total)) {
                break;
            }
            size_t needed = total + (size_t)dwSize + 1;
            if (needed > cap) {
                size_t nc = cap;
                while (nc < needed) nc *= 2;
                char *nb = (char *)realloc(json_buf, nc);
                if (!nb) break;
                json_buf = nb;
                cap = nc;
            }
            DWORD dwRead = 0;
            if (!fnReadData(hRequest, json_buf + total, dwSize, &dwRead) || dwRead == 0) break;
            total += dwRead;
        }
        json_buf[total] = '\0';
    }

    if (fnClose) {
        if (hRequest) { fnClose(hRequest); hRequest = NULL; }
        if (hConnect) { fnClose(hConnect); hConnect = NULL; }
        if (hSession) { fnClose(hSession); hSession = NULL; }
    }
    if (InterlockedCompareExchange(&g_abortUpdate, 0, 0) != 0) { free(json_buf); goto done; }

    if (!json_buf || total == 0) {
        free(json_buf);
        swprintf(res->error_msg, 256, L"Empty response received from GitHub.");
        goto done;
    }

    JsonValue *parsed = json_parse(json_buf);
    free(json_buf);
    JsonValue *root = parsed;
    if (parsed && parsed->type == JSON_ARRAY) {
        root = (parsed->u.arr.count > 0) ? parsed->u.arr.items[0] : NULL;
    }
    if (!root || root->type != JSON_OBJECT) {
        json_free(parsed);
        swprintf(res->error_msg, 256, L"Invalid JSON returned by GitHub Releases.");
        goto done;
    }

    if (json_get_bool_member(root, "draft", false) ||
        (!include_pre && json_get_bool_member(root, "prerelease", false))) {
        res->success = true;
        res->update_available = false;
        json_free(parsed);
        goto done;
    }

    const char *tag = json_get_string_member(root, "tag_name", NULL);
    if (!tag || !*tag) {
        res->success = true;
        res->update_available = false;
        json_free(parsed);
        goto done;
    }

    const char *trimmed = skip_v_prefix(tag);
    copy_utf8_trunc(res->latest_version, sizeof(res->latest_version), trimmed);
    const char *body = json_get_string_member(root, "body", "");
    copy_utf8_trunc(res->body, sizeof(res->body), body);

    if (updater_is_newer_version_ex(trimmed, APP_VERSION_A, include_pre)) {
        res->update_available = true;
        JsonValue *assets = json_object_get(root, "assets");
        if (assets && assets->type == JSON_ARRAY) {
            for (size_t i = 0; i < assets->u.arr.count; i++) {
                JsonValue *a = assets->u.arr.items[i];
                const char *aname = json_get_string_member(a, "name", "");
                if (ends_with_ci(aname, "Setup.exe") || _stricmp(aname, "SmartTaskbarDaemon.exe") == 0) {
                    const char *dl = json_get_string_member(a, "browser_download_url", "");
                    if (*dl && _strnicmp(dl, "https://", 8) == 0 &&
                        strlen(dl) < sizeof(res->download_url)) {
                        settings_copy_str(res->download_url, sizeof(res->download_url), dl);
                        if (ends_with_ci(aname, "Setup.exe")) break;
                    }
                }
            }
        }
    }
    res->success = true;
    json_free(parsed);

done:
    if (fnClose) {
        if (hRequest) fnClose(hRequest);
        if (hConnect) fnClose(hConnect);
        if (hSession) fnClose(hSession);
    }
    if (hWinHttp) FreeLibrary(hWinHttp);
    if (InterlockedCompareExchange(&g_abortUpdate, 0, 0) != 0 ||
        !hNotify || !IsWindow(hNotify) ||
        !PostMessageW(hNotify, WM_APP_UPDATE_RESULT, 0, (LPARAM)res)) {
        free(res);
        InterlockedExchange(&g_isChecking, 0);
    }
    return 0;
}

bool updater_is_checking(void) {
    return InterlockedCompareExchange(&g_isChecking, 0, 0) != 0;
}

bool updater_should_check_now(const AppSettings *settings) {
    if (!settings || !settings->check_for_updates) return false;

    FILETIME ft_last;
    if (!settings_parse_iso_to_filetime_utc(settings->last_update_check, &ft_last)) {
        return true;
    }

    FILETIME ft_now;
    GetSystemTimeAsFileTime(&ft_now);

    ULARGE_INTEGER u_last, u_now;
    u_last.LowPart = ft_last.dwLowDateTime;
    u_last.HighPart = ft_last.dwHighDateTime;
    u_now.LowPart = ft_now.dwLowDateTime;
    u_now.HighPart = ft_now.dwHighDateTime;

    if (u_now.QuadPart <= u_last.QuadPart) return false;
    ULONGLONG diff_sec = (u_now.QuadPart - u_last.QuadPart) / 10000000ULL;

    ULONGLONG threshold_sec = 86400ULL;
    switch (settings->update_frequency) {
        case UPDATE_FREQ_HOUR:  threshold_sec = 3600ULL; break;
        case UPDATE_FREQ_DAY:   threshold_sec = 86400ULL; break;
        case UPDATE_FREQ_WEEK:  threshold_sec = 7ULL * 86400ULL; break;
        case UPDATE_FREQ_MONTH: threshold_sec = 30ULL * 86400ULL; break;
    }
    return diff_sec >= threshold_sec;
}

void updater_check_async(HWND hDaemonWnd, bool manual_check, AppSettings *settings) {
    if (!hDaemonWnd || !settings) return;
    if (g_promptOpen) {
        if (manual_check) settings_ui_on_update_done();
        return;
    }
    if (InterlockedCompareExchange(&g_isChecking, 1, 0) != 0) {
        return;
    }

    if (g_hUpdateThread) {
        CloseHandle(g_hUpdateThread);
        g_hUpdateThread = NULL;
    }
    InterlockedExchange(&g_abortUpdate, 0);

    UpdateThreadCtx *ctx = (UpdateThreadCtx *)malloc(sizeof(UpdateThreadCtx));
    if (!ctx) {
        InterlockedExchange(&g_isChecking, 0);
        settings_ui_on_update_done();
        return;
    }
    ctx->hNotifyWnd = hDaemonWnd;
    ctx->manual_check = manual_check;
    settings_lock();
    ctx->include_prereleases = settings->include_prereleases;
    settings_unlock();

    HANDLE hThread = CreateThread(NULL, 0, UpdateWorkerThread, ctx, 0, NULL);
    if (hThread) {
        g_hUpdateThread = hThread;
    } else {
        free(ctx);
        InterlockedExchange(&g_isChecking, 0);
        settings_ui_on_update_done();
    }
}

static bool is_user_busy_or_fullscreen(void) {
    if (taskbar_is_foreground_fullscreen()) {
        return true;
    }

    HMODULE hShell = GetModuleHandleW(L"shell32.dll");
    bool owns = false;
    if (!hShell) {
        hShell = LoadLibraryW(L"shell32.dll");
        owns = (hShell != NULL);
    }
    bool busy = false;
    if (hShell) {
        typedef HRESULT (WINAPI *pfnQUNS)(QUERY_USER_NOTIFICATION_STATE *);
        FARPROC p = GetProcAddress(hShell, "SHQueryUserNotificationState");
        pfnQUNS fnQuns = NULL;
        memcpy(&fnQuns, &p, sizeof(fnQuns));
        if (fnQuns) {
            QUERY_USER_NOTIFICATION_STATE st = QUNS_ACCEPTS_NOTIFICATIONS;
            if (SUCCEEDED(fnQuns(&st)) && st != QUNS_ACCEPTS_NOTIFICATIONS) {
                busy = true;
            }
        }
        if (owns) FreeLibrary(hShell);
    }
    return busy;
}

static void show_update_prompt_dialog(HWND hDaemonWnd, HWND hOwner, AppSettings *settings, const UpdateCheckResult *res) {
    if (!res || g_promptOpen) return;
    g_promptOpen = true;

    UINT flags = hOwner ? 0 : (MB_SETFOREGROUND | MB_TOPMOST);
    wchar_t verW[32], bodyW[512], urlW[512];
    utf8_to_wide(res->latest_version, verW, 32);
    utf8_to_wide(res->body, bodyW, 512);
    utf8_to_wide(res->download_url, urlW, 512);

    wchar_t prompt[1024];
    swprintf(prompt, 1024,
             L"A new version (v%ls) is available!\n\nChanges:\n%.360ls\n\n"
             L"Yes: Download and install now\nNo: Skip v%ls\nCancel: Remind me later",
             verW, bodyW[0] ? bodyW : L"(See release notes on GitHub)", verW);

    int ans = MessageBoxW(hOwner, prompt, L"SmartTaskbar++ Update Available",
                          MB_YESNOCANCEL | MB_ICONINFORMATION | flags);
    if (InterlockedCompareExchange(&g_abortUpdate, 0, 0) != 0 || (hDaemonWnd && !IsWindow(hDaemonWnd))) {
        g_promptOpen = false;
        return;
    }
    HWND safeOwner = (hOwner && IsWindow(hOwner)) ? hOwner : NULL;
    UINT safeFlags = safeOwner ? 0 : (MB_SETFOREGROUND | MB_TOPMOST);

    if (ans == IDYES) {
        HINSTANCE hExec = (_wcsnicmp(urlW, L"https://", 8) == 0)
            ? ShellExecuteW(NULL, L"open", urlW, NULL, NULL, SW_SHOWNORMAL)
            : (HINSTANCE)0;
        if ((INT_PTR)hExec > 32) {
            if (hDaemonWnd && IsWindow(hDaemonWnd)) {
                PostMessageW(hDaemonWnd, WM_CLOSE, 0, 0);
            }
        } else {
            MessageBoxW(safeOwner, L"Could not open the update download link in your browser.",
                        L"Update Error", MB_OK | MB_ICONWARNING | safeFlags);
        }
    } else if (ans == IDNO && settings) {
        settings_lock();
        settings_copy_str(settings->skipped_version, sizeof(settings->skipped_version), res->latest_version);
        settings_unlock();
        settings_save_locked(settings);
    } else if (ans == IDCANCEL) {
        /* Remind me later: clear balloon dedup so future scheduled checks can notify again */
        g_balloonNotifiedVer[0] = '\0';
    }

    g_promptOpen = false;
}

static void set_pending_update(UpdateCheckResult *res) {
    if (g_pendingUpdate && g_pendingUpdate != res) {
        free(g_pendingUpdate);
    }
    g_pendingUpdate = res;
}

static void try_notify_pending(HWND hDaemonWnd, HWND hSettingsWnd, AppSettings *settings) {
    (void)hDaemonWnd;
    if (!g_pendingUpdate) return;
    if (hSettingsWnd && IsWindow(hSettingsWnd)) return;

    if (settings) {
        settings_lock();
        bool skipped = (settings->skipped_version[0] &&
                        _stricmp(skip_v_prefix(settings->skipped_version), g_pendingUpdate->latest_version) == 0);
        settings_unlock();
        if (skipped) {
            free(g_pendingUpdate);
            g_pendingUpdate = NULL;
            return;
        }
    }

    if (_stricmp(g_balloonNotifiedVer, g_pendingUpdate->latest_version) == 0) {
        return;
    }
    if (is_user_busy_or_fullscreen()) {
        return;
    }

    wchar_t verW[32], msg[256];
    utf8_to_wide(g_pendingUpdate->latest_version, verW, 32);
    swprintf(msg, 256, L"Version v%ls is available. Click this notification to download or skip.", verW);
    if (tray_show_update_balloon(L"SmartTaskbar++ Update Available", msg)) {
        strncpy(g_balloonNotifiedVer, g_pendingUpdate->latest_version, sizeof(g_balloonNotifiedVer) - 1);
        g_balloonNotifiedVer[sizeof(g_balloonNotifiedVer) - 1] = '\0';
        daemon_log("updater: showed Windows notification for v%s", g_pendingUpdate->latest_version);
    }
}

bool updater_has_unnotified_pending(void) {
    return g_pendingUpdate != NULL &&
           _stricmp(g_balloonNotifiedVer, g_pendingUpdate->latest_version) != 0;
}

void updater_flush_pending(HWND hDaemonWnd, HWND hSettingsWnd, AppSettings *settings) {
    try_notify_pending(hDaemonWnd, hSettingsWnd, settings);
}

void updater_on_balloon_click(HWND hDaemonWnd, HWND hSettingsWnd, AppSettings *settings) {
    if (g_promptOpen) return;
    if (!g_pendingUpdate) {
        if (hDaemonWnd) PostMessageW(hDaemonWnd, WM_APP_SHOW_SETTINGS, 0, 0);
        return;
    }
    UpdateCheckResult *res = g_pendingUpdate;
    g_pendingUpdate = NULL;
    HWND hOwner = (hSettingsWnd && IsWindow(hSettingsWnd)) ? hSettingsWnd : NULL;
    show_update_prompt_dialog(hDaemonWnd, hOwner, settings, res);
    free(res);
}

void updater_cleanup(void) {
    InterlockedExchange(&g_abortUpdate, 1);
    HANDLE hThread = g_hUpdateThread;
    g_hUpdateThread = NULL;
    bool joined = true;
    if (hThread) {
        if (WaitForSingleObject(hThread, 2500) != WAIT_OBJECT_0) {
            joined = false;
        }
        CloseHandle(hThread);
    }
    if (joined) InterlockedExchange(&g_isChecking, 0);
    if (g_pendingUpdate) {
        free(g_pendingUpdate);
        g_pendingUpdate = NULL;
    }
    g_balloonNotifiedVer[0] = '\0';
}

void updater_handle_result(HWND hDaemonWnd, HWND hSettingsWnd, AppSettings *settings, UpdateCheckResult *res) {
    InterlockedExchange(&g_isChecking, 0);
    if (!res) return;

    if (res->success && settings) {
        settings_lock();
        settings_format_now_utc_iso(settings->last_update_check, sizeof(settings->last_update_check));
        settings_unlock();
        settings_save_locked(settings);
    }

    settings_ui_on_update_done();

    HWND hOwner = (hSettingsWnd && IsWindow(hSettingsWnd)) ? hSettingsWnd : NULL;
    UINT flags = hOwner ? 0 : (MB_SETFOREGROUND | MB_TOPMOST);

    if (!res->success) {
        if (res->manual_check && !g_promptOpen) {
            g_promptOpen = true;
            wchar_t msg[512];
            swprintf(msg, 512, L"Failed to check for updates.\n\n%ls",
                     res->error_msg[0] ? res->error_msg : L"Unknown error.");
            MessageBoxW(hOwner, msg, L"Update Error", MB_OK | MB_ICONWARNING | flags);
            g_promptOpen = false;
        }
        free(res);
        return;
    }

    if (res->update_available) {
        if (!res->download_url[0]) {
            if (res->manual_check && !g_promptOpen) {
                g_promptOpen = true;
                wchar_t verW[32], msg[256];
                utf8_to_wide(res->latest_version, verW, 32);
                swprintf(msg, 256, L"Version v%ls is available, but no downloadable release asset was found.", verW);
                MessageBoxW(hOwner, msg, L"Update Available", MB_OK | MB_ICONINFORMATION | flags);
                g_promptOpen = false;
            }
            free(res);
            return;
        }

        if (!res->manual_check && settings) {
            settings_lock();
            bool skipped = (settings->skipped_version[0] &&
                            _stricmp(skip_v_prefix(settings->skipped_version), res->latest_version) == 0);
            settings_unlock();
            if (skipped) {
                free(res);
                return;
            }
        }

        if (g_promptOpen) {
            set_pending_update(res);
            return;
        }

        if (res->manual_check || hOwner) {
            if (g_pendingUpdate) {
                free(g_pendingUpdate);
                g_pendingUpdate = NULL;
            }
            show_update_prompt_dialog(hDaemonWnd, hOwner, settings, res);
            free(res);
            return;
        }

        set_pending_update(res);
        try_notify_pending(hDaemonWnd, hSettingsWnd, settings);
        return;
    } else if (res->manual_check && !g_promptOpen) {
        if (g_pendingUpdate) {
            free(g_pendingUpdate);
            g_pendingUpdate = NULL;
        }
        g_promptOpen = true;
        wchar_t msg[128];
#ifdef APP_VER_MAJ
        swprintf(msg, 128, L"You are running the latest version (v%d.%d.%d).", APP_VER_MAJ, APP_VER_MIN, APP_VER_PAT);
#else
        swprintf(msg, 128, L"You are running the latest version (v%ls).", APP_VERSION_W);
#endif
        MessageBoxW(hOwner, msg, L"No Updates Found", MB_OK | MB_ICONINFORMATION | flags);
        g_promptOpen = false;
    }

    free(res);
}
