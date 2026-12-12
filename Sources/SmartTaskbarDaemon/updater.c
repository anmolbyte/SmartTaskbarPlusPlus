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

void daemon_log(const char *fmt, ...);
void settings_ui_on_update_done(void);

static volatile LONG g_isChecking = 0;

typedef struct {
    HWND hNotifyWnd;
    bool manual_check;
} UpdateThreadCtx;

static void parse_semver(const char *ver, int *maj, int *min, int *pat) {
    *maj = 0; *min = 0; *pat = 0;
    if (!ver) return;
    if (*ver == 'v' || *ver == 'V') ver++;
    sscanf(ver, "%d.%d.%d", maj, min, pat);
}

static bool is_newer_version(const char *latest, const char *current) {
    int l1, l2, l3, c1, c2, c3;
    parse_semver(latest, &l1, &l2, &l3);
    parse_semver(current, &c1, &c2, &c3);
    if (l1 != c1) return l1 > c1;
    if (l2 != c2) return l2 > c2;
    return l3 > c3;
}

static bool ends_with_ci(const char *s, const char *suffix) {
    if (!s || !suffix) return false;
    size_t slen = strlen(s);
    size_t flen = strlen(suffix);
    if (slen < flen) return false;
    return _stricmp(s + (slen - flen), suffix) == 0;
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

static DWORD WINAPI UpdateWorkerThread(LPVOID lpParam) {
    UpdateThreadCtx *ctx = (UpdateThreadCtx *)lpParam;
    HWND hNotify = ctx->hNotifyWnd;
    bool manual = ctx->manual_check;
    free(ctx);

    UpdateCheckResult *res = (UpdateCheckResult *)calloc(1, sizeof(UpdateCheckResult));
    if (!res) {
        InterlockedExchange(&g_isChecking, 0);
        return 0;
    }
    res->manual_check = manual;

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
    pfnWinHttpCloseHandle        fnClose      = (pfnWinHttpCloseHandle)(void *)GetProcAddress(hWinHttp, "WinHttpCloseHandle");

    if (!fnOpen || !fnTimeouts || !fnConnect || !fnOpenReq || !fnSendReq ||
        !fnRecvResp || !fnQueryHdr || !fnQueryAvail || !fnReadData || !fnClose) {
        swprintf(res->error_msg, 256, L"Required WinHTTP exports were not found.");
        goto done;
    }

    HINTERNET hSession = fnOpen(L"SmartTaskbar-App",
                                WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                WINHTTP_NO_PROXY_NAME,
                                WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) {
        swprintf(res->error_msg, 256, L"WinHttpOpen failed (error %lu).", GetLastError());
        goto done;
    }

    fnTimeouts(hSession, 5000, 5000, 5000, 10000);

    HINTERNET hConnect = fnConnect(hSession, L"api.github.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!hConnect) {
        swprintf(res->error_msg, 256, L"Could not connect to GitHub (error %lu).", GetLastError());
        fnClose(hSession);
        goto done;
    }

    HINTERNET hRequest = fnOpenReq(hConnect, L"GET",
                                   L"/repos/anmolbyte/SmartTaskbarPlusPlus/releases/latest",
                                   NULL, WINHTTP_NO_REFERER,
                                   WINHTTP_DEFAULT_ACCEPT_TYPES,
                                   WINHTTP_FLAG_SECURE);
    if (!hRequest) {
        swprintf(res->error_msg, 256, L"WinHttpOpenRequest failed (error %lu).", GetLastError());
        fnClose(hConnect);
        fnClose(hSession);
        goto done;
    }

    BOOL ok = fnSendReq(hRequest,
                        L"Accept: application/vnd.github+json\r\n",
                        (DWORD)-1L,
                        WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
    if (ok) ok = fnRecvResp(hRequest, NULL);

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
        fnClose(hRequest);
        fnClose(hConnect);
        fnClose(hSession);
        goto done;
    }

    size_t cap = 4096;
    size_t total = 0;
    char *json_buf = (char *)malloc(cap);
    if (json_buf) {
        DWORD dwSize = 0;
        while (fnQueryAvail(hRequest, &dwSize) && dwSize > 0) {
            if (total + dwSize + 1 > 512 * 1024) break;
            if (total + dwSize + 1 > cap) {
                while (cap < total + dwSize + 1) cap *= 2;
                char *nb = (char *)realloc(json_buf, cap);
                if (!nb) break;
                json_buf = nb;
            }
            DWORD dwRead = 0;
            if (!fnReadData(hRequest, json_buf + total, dwSize, &dwRead) || dwRead == 0) break;
            total += dwRead;
        }
        json_buf[total] = '\0';
    }

    fnClose(hRequest);
    fnClose(hConnect);
    fnClose(hSession);

    if (!json_buf || total == 0) {
        free(json_buf);
        swprintf(res->error_msg, 256, L"Empty response received from GitHub.");
        goto done;
    }

    JsonValue *root = json_parse(json_buf);
    free(json_buf);
    if (!root || root->type != JSON_OBJECT) {
        json_free(root);
        swprintf(res->error_msg, 256, L"Invalid JSON returned by GitHub Releases.");
        goto done;
    }

    const char *tag = json_get_string_member(root, "tag_name", NULL);
    if (!tag || !*tag) {
        res->success = true;
        res->update_available = false;
        json_free(root);
        goto done;
    }

    const char *trimmed = (*tag == 'v' || *tag == 'V') ? tag + 1 : tag;
    strncpy(res->latest_version, trimmed, sizeof(res->latest_version) - 1);
    const char *body = json_get_string_member(root, "body", "");
    strncpy(res->body, body, sizeof(res->body) - 1);

    if (is_newer_version(trimmed, APP_VERSION_A)) {
        res->update_available = true;
        JsonValue *assets = json_object_get(root, "assets");
        if (assets && assets->type == JSON_ARRAY) {
            for (size_t i = 0; i < assets->u.arr.count; i++) {
                JsonValue *a = assets->u.arr.items[i];
                const char *aname = json_get_string_member(a, "name", "");
                if (ends_with_ci(aname, "Setup.exe") || _stricmp(aname, "SmartTaskbarDaemon.exe") == 0) {
                    const char *dl = json_get_string_member(a, "browser_download_url", "");
                    if (*dl && _strnicmp(dl, "https://", 8) == 0) {
                        strncpy(res->download_url, dl, sizeof(res->download_url) - 1);
                        if (ends_with_ci(aname, "Setup.exe")) break;
                    }
                }
            }
        }
    }
    res->success = true;
    json_free(root);

done:
    if (hWinHttp) FreeLibrary(hWinHttp);
    InterlockedExchange(&g_isChecking, 0);
    if (!hNotify || !IsWindow(hNotify) || !PostMessageW(hNotify, WM_APP_UPDATE_RESULT, 0, (LPARAM)res)) {
        free(res);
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
    if (InterlockedCompareExchange(&g_isChecking, 1, 0) != 0) {
        return;
    }

    UpdateThreadCtx *ctx = (UpdateThreadCtx *)malloc(sizeof(UpdateThreadCtx));
    if (!ctx) {
        InterlockedExchange(&g_isChecking, 0);
        settings_ui_on_update_done();
        return;
    }
    ctx->hNotifyWnd = hDaemonWnd;
    ctx->manual_check = manual_check;

    HANDLE hThread = CreateThread(NULL, 0, UpdateWorkerThread, ctx, 0, NULL);
    if (hThread) {
        CloseHandle(hThread);
    } else {
        free(ctx);
        InterlockedExchange(&g_isChecking, 0);
        settings_ui_on_update_done();
    }
}

void updater_handle_result(HWND hDaemonWnd, HWND hSettingsWnd, AppSettings *settings, UpdateCheckResult *res) {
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
        if (res->manual_check) {
            wchar_t msg[512];
            swprintf(msg, 512, L"Failed to check for updates.\n\n%ls",
                     res->error_msg[0] ? res->error_msg : L"Unknown error.");
            MessageBoxW(hOwner, msg, L"Update Error", MB_OK | MB_ICONWARNING | flags);
        }
        free(res);
        return;
    }

    if (res->update_available) {
        if (!res->download_url[0]) {
            if (res->manual_check) {
                wchar_t verW[32], msg[256];
                utf8_to_wide(res->latest_version, verW, 32);
                swprintf(msg, 256, L"Version v%ls is available, but no downloadable release asset was found.", verW);
                MessageBoxW(hOwner, msg, L"Update Available", MB_OK | MB_ICONINFORMATION | flags);
            }
            free(res);
            return;
        }

        wchar_t verW[32], bodyW[512], urlW[512];
        utf8_to_wide(res->latest_version, verW, 32);
        utf8_to_wide(res->body, bodyW, 512);
        utf8_to_wide(res->download_url, urlW, 512);

        wchar_t prompt[1024];
        swprintf(prompt, 1024,
                 L"A new version (v%ls) is available!\n\nChanges:\n%.420ls\n\nWould you like to download and install it now?",
                 verW, bodyW[0] ? bodyW : L"(See release notes on GitHub)");

        int ans = MessageBoxW(hOwner, prompt, L"Update Available", MB_YESNO | MB_ICONINFORMATION | flags);
        if (ans == IDYES) {
            HINSTANCE hExec = (_wcsnicmp(urlW, L"https://", 8) == 0)
                ? ShellExecuteW(NULL, L"open", urlW, NULL, NULL, SW_SHOWNORMAL)
                : (HINSTANCE)0;
            if ((INT_PTR)hExec > 32) {
                if (hDaemonWnd && IsWindow(hDaemonWnd)) {
                    PostMessageW(hDaemonWnd, WM_CLOSE, 0, 0);
                }
            } else {
                MessageBoxW(hOwner, L"Could not open the update download link in your browser.",
                            L"Update Error", MB_OK | MB_ICONWARNING | flags);
            }
        }
    } else if (res->manual_check) {
        wchar_t msg[128];
        swprintf(msg, 128, L"You are running the latest version (v%ls).", APP_VERSION_W);
        MessageBoxW(hOwner, msg, L"No Updates Found", MB_OK | MB_ICONINFORMATION | flags);
    }

    free(res);
}
