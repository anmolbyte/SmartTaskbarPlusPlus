#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#include <shellapi.h>
#include <bcrypt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "updater.h"
#include "json_util.h"
#include "resource.h"
#include "taskbar_engine.h"
#include "tray.h"

void daemon_log(const char *fmt, ...);
void settings_ui_on_update_done(void);
int settings_ui_get_active_tab(void);
void daemon_refresh_update_badge(void);

static bool get_reopen_settings_flag_path(wchar_t *out, size_t max_chars) {
    if (!out || max_chars == 0) return false;
    wchar_t tempDir[MAX_PATH];
    DWORD tdLen = GetTempPathW(MAX_PATH, tempDir);
    if (tdLen == 0 || tdLen >= MAX_PATH) return false;
    int n = _snwprintf(out, max_chars, L"%lsSmartTaskbar_ReopenSettings.flag", tempDir);
    return (n > 0 && (size_t)n < max_chars);
}

static void write_reopen_settings_flag(int tab_index) {
    wchar_t path[MAX_PATH];
    if (!get_reopen_settings_flag_path(path, MAX_PATH)) return;
    if (tab_index < 0 || tab_index > 7) tab_index = 7;
    HANDLE hFile = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) return;
    char buf[16];
    int len = snprintf(buf, sizeof(buf), "%d", tab_index);
    DWORD written = 0;
    if (len > 0) WriteFile(hFile, buf, (DWORD)len, &written, NULL);
    CloseHandle(hFile);
}

static void delete_reopen_settings_flag(void) {
    wchar_t path[MAX_PATH];
    if (get_reopen_settings_flag_path(path, MAX_PATH)) {
        DeleteFileW(path);
    }
}

int updater_consume_reopen_settings_tab(void) {
    wchar_t path[MAX_PATH];
    if (!get_reopen_settings_flag_path(path, MAX_PATH)) return -1;
    HANDLE hFile = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) return -1;

    FILETIME ftWrite, ftNow;
    bool fresh = false;
    if (GetFileTime(hFile, NULL, NULL, &ftWrite)) {
        GetSystemTimeAsFileTime(&ftNow);
        ULARGE_INTEGER uW, uN;
        uW.LowPart = ftWrite.dwLowDateTime; uW.HighPart = ftWrite.dwHighDateTime;
        uN.LowPart = ftNow.dwLowDateTime;   uN.HighPart = ftNow.dwHighDateTime;
        if (uN.QuadPart >= uW.QuadPart && (uN.QuadPart - uW.QuadPart) <= 300ULL * 10000000ULL) {
            fresh = true;
        }
    }

    char buf[16] = "";
    DWORD readBytes = 0;
    ReadFile(hFile, buf, sizeof(buf) - 1, &readBytes, NULL);
    buf[readBytes] = '\0';
    CloseHandle(hFile);
    DeleteFileW(path);

    if (!fresh) return -1;
    int tab = atoi(buf);
    if (tab < 0 || tab > 7) tab = 7;
    return tab;
}

#define DEFAULT_RELEASES_URL "https://github.com/anmolbyte/SmartTaskbarPlusPlus/releases/latest"
#define MAX_UPDATE_DOWNLOAD_BYTES (64ULL * 1024ULL * 1024ULL)
#define MIN_UPDATE_BINARY_BYTES   (64ULL * 1024ULL)

static volatile LONG g_isChecking = 0;
static volatile LONG g_isInstalling = 0;
static volatile LONG g_abortUpdate = 0;
static HANDLE g_hUpdateThread = NULL;
static HANDLE g_hInstallThread = NULL;
static UpdateCheckResult *g_pendingUpdate = NULL;
static UpdateInstallResult *g_deferredInstall = NULL;
static char g_balloonNotifiedVer[32] = "";
static char g_autoInstallDeclinedVer[32] = "";
static bool g_installIsAuto = false;
static bool g_pendingNeedsFlush = false;
static bool g_promptOpen = false;

static bool is_user_busy_or_fullscreen(void);

typedef struct {
    HWND hNotifyWnd;
    bool manual_check;
    bool include_prereleases;
} UpdateThreadCtx;

typedef struct {
    HWND hNotifyWnd;
    bool is_installer;
    char version[32];
    char download_url[512];
    char expected_sha256[65];
    char release_page_url[512];
} InstallThreadCtx;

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

static bool is_all_digits_range(const char *s, size_t len) {
    if (len == 0) return false;
    for (size_t i = 0; i < len; i++) {
        if (s[i] < '0' || s[i] > '9') return false;
    }
    return true;
}

/* SemVer 2.0.0 §11.4 prerelease comparison: returns <0, 0, or >0. */
static int compare_prerelease(const char *a, const char *b) {
    const char *pa = a;
    const char *pb = b;
    while (pa && pb) {
        const char *ea = pa;
        while (*ea && *ea != '.' && *ea != '+') ea++;
        const char *eb = pb;
        while (*eb && *eb != '.' && *eb != '+') eb++;

        size_t la = (size_t)(ea - pa);
        size_t lb = (size_t)(eb - pb);

        bool a_end = (la == 0);
        bool b_end = (lb == 0);
        if (a_end || b_end) {
            if (a_end && b_end) return 0;
            return a_end ? -1 : 1;
        }

        bool na = is_all_digits_range(pa, la);
        bool nb = is_all_digits_range(pb, lb);

        if (na && nb) {
            /* Strip leading zeros and compare numerically without overflow */
            const char *da = pa;
            const char *db = pb;
            while (da < ea && *da == '0') da++;
            while (db < eb && *db == '0') db++;
            size_t zda = (size_t)(ea - da);
            size_t zdb = (size_t)(eb - db);
            if (zda != zdb) return (zda < zdb) ? -1 : 1;
            int cmp = (zda > 0) ? memcmp(da, db, zda) : 0;
            if (cmp != 0) return cmp;
        } else if (na != nb) {
            /* Numeric identifiers always have lower precedence than non-numeric */
            return na ? -1 : 1;
        } else {
            size_t m = (la < lb) ? la : lb;
            for (size_t i = 0; i < m; i++) {
                int ca = tolower((unsigned char)pa[i]);
                int cb = tolower((unsigned char)pb[i]);
                if (ca != cb) return (ca < cb) ? -1 : 1;
            }
            if (la != lb) return (la < lb) ? -1 : 1;
        }

        pa = (*ea == '.') ? (ea + 1) : NULL;
        pb = (*eb == '.') ? (eb + 1) : NULL;
    }

    if (pa == NULL && pb == NULL) return 0;
    return (pa == NULL) ? -1 : 1;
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
        if (ls && cs) return compare_prerelease(ls + 1, cs + 1) > 0;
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

bool updater_parse_sha256_digest(const char *digest, char out_hex[65]) {
    if (out_hex) out_hex[0] = '\0';
    if (!digest || !out_hex) return false;
    if (_strnicmp(digest, "sha256:", 7) != 0) return false;
    const char *hex = digest + 7;
    if (strlen(hex) != 64) return false;
    for (int i = 0; i < 64; i++) {
        unsigned char c = (unsigned char)hex[i];
        if (!isxdigit(c)) {
            out_hex[0] = '\0';
            return false;
        }
        out_hex[i] = (char)tolower(c);
    }
    out_hex[64] = '\0';
    return true;
}

static bool is_allowed_host_a(const char *host) {
    if (!host || !*host) return false;
    return _stricmp(host, "github.com") == 0 ||
           ends_with_ci(host, ".github.com") ||
           ends_with_ci(host, ".githubusercontent.com");
}

bool updater_is_allowed_download_url(const char *url) {
    if (!url || _strnicmp(url, "https://", 8) != 0) return false;
    const char *host_start = url + 8;
    const char *host_end = host_start;
    while (*host_end && *host_end != '/' && *host_end != '?' && *host_end != '#' && *host_end != ':') {
        host_end++;
    }
    size_t hlen = (size_t)(host_end - host_start);
    if (hlen == 0 || hlen >= 256) return false;
    char host[256];
    memcpy(host, host_start, hlen);
    host[hlen] = '\0';
    return is_allowed_host_a(host);
}

bool updater_select_asset(const char *const *asset_names, size_t count, bool installed_mode,
                          int *out_index, bool *out_is_installer) {
    if (out_index) *out_index = -1;
    if (out_is_installer) *out_is_installer = false;
    if (!asset_names || count == 0) return false;

    int setup_idx = -1;
    int exe_idx = -1;
    for (size_t i = 0; i < count; i++) {
        const char *name = asset_names[i];
        if (!name || !*name) continue;
        if (setup_idx < 0 && ends_with_ci(name, "Setup.exe")) {
            setup_idx = (int)i;
        } else if (exe_idx < 0 && _stricmp(name, "SmartTaskbarDaemon.exe") == 0) {
            exe_idx = (int)i;
        }
    }

    if (installed_mode) {
        if (setup_idx >= 0) {
            if (out_index) *out_index = setup_idx;
            if (out_is_installer) *out_is_installer = true;
            return true;
        }
        return false;
    }

    if (exe_idx >= 0) {
        if (out_index) *out_index = exe_idx;
        if (out_is_installer) *out_is_installer = false;
        return true;
    }
    if (setup_idx >= 0) {
        if (out_index) *out_index = setup_idx;
        if (out_is_installer) *out_is_installer = true;
        return true;
    }
    return false;
}

static bool get_exe_dir(wchar_t *out_dir, size_t max_chars) {
    if (!out_dir || max_chars == 0) return false;
    DWORD len = GetModuleFileNameW(NULL, out_dir, (DWORD)max_chars);
    if (len == 0 || len >= max_chars) return false;
    wchar_t *slash = wcsrchr(out_dir, L'\\');
    if (!slash) return false;
    *slash = L'\0';
    return true;
}

bool updater_is_installed_mode(void) {
    wchar_t dir[MAX_PATH];
    if (!get_exe_dir(dir, MAX_PATH)) return false;
    wchar_t unins[MAX_PATH];
    int n = _snwprintf(unins, MAX_PATH, L"%ls\\unins000.exe", dir);
    if (n <= 0 || n >= MAX_PATH) return false;
    DWORD attr = GetFileAttributesW(unins);
    return (attr != INVALID_FILE_ATTRIBUTES) && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

static void sanitize_version_for_filename(const char *ver, wchar_t *out, size_t out_chars) {
    if (!out || out_chars == 0) return;
    size_t j = 0;
    if (ver) {
        for (size_t i = 0; ver[i] && j + 1 < out_chars; i++) {
            unsigned char c = (unsigned char)ver[i];
            if (isalnum(c) || c == '.' || c == '-' || c == '_') {
                out[j++] = (wchar_t)c;
            }
        }
    }
    if (j == 0 && out_chars > 6) {
        wcscpy(out, L"latest");
        return;
    }
    out[j] = L'\0';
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

static void open_url_in_browser(HWND hOwner, const char *url) {
    const char *target = (url && _strnicmp(url, "https://", 8) == 0) ? url : DEFAULT_RELEASES_URL;
    wchar_t urlW[512];
    utf8_to_wide(target, urlW, 512);
    HINSTANCE hExec = ShellExecuteW(hOwner, L"open", urlW, NULL, NULL, SW_SHOWNORMAL);
    if ((INT_PTR)hExec <= 32) {
        UINT safeFlags = (hOwner && IsWindow(hOwner)) ? 0 : (MB_SETFOREGROUND | MB_TOPMOST);
        MessageBoxW(hOwner, L"Could not open the release page in your browser.",
                    L"Update Error", MB_OK | MB_ICONWARNING | safeFlags);
    }
}

typedef HINTERNET (WINAPI *pfnWinHttpOpen)(LPCWSTR, DWORD, LPCWSTR, LPCWSTR, DWORD);
typedef BOOL      (WINAPI *pfnWinHttpSetTimeouts)(HINTERNET, int, int, int, int);
typedef BOOL      (WINAPI *pfnWinHttpSetOption)(HINTERNET, DWORD, LPVOID, DWORD);
typedef BOOL      (WINAPI *pfnWinHttpCrackUrl)(LPCWSTR, DWORD, DWORD, LPURL_COMPONENTS);
typedef HINTERNET (WINAPI *pfnWinHttpConnect)(HINTERNET, LPCWSTR, INTERNET_PORT, DWORD);
typedef HINTERNET (WINAPI *pfnWinHttpOpenRequest)(HINTERNET, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR *, DWORD);
typedef BOOL      (WINAPI *pfnWinHttpSendRequest)(HINTERNET, LPCWSTR, DWORD, LPVOID, DWORD, DWORD, DWORD_PTR);
typedef BOOL      (WINAPI *pfnWinHttpReceiveResponse)(HINTERNET, LPVOID);
typedef BOOL      (WINAPI *pfnWinHttpQueryHeaders)(HINTERNET, DWORD, LPCWSTR, LPVOID, LPDWORD, LPDWORD);
typedef BOOL      (WINAPI *pfnWinHttpQueryDataAvailable)(HINTERNET, LPDWORD);
typedef BOOL      (WINAPI *pfnWinHttpReadData)(HINTERNET, LPVOID, DWORD, LPDWORD);
typedef BOOL      (WINAPI *pfnWinHttpCloseHandle)(HINTERNET);

typedef NTSTATUS (WINAPI *pfnBCryptOpenAlgorithmProvider)(BCRYPT_ALG_HANDLE *, LPCWSTR, LPCWSTR, ULONG);
typedef NTSTATUS (WINAPI *pfnBCryptCloseAlgorithmProvider)(BCRYPT_ALG_HANDLE, ULONG);
typedef NTSTATUS (WINAPI *pfnBCryptCreateHash)(BCRYPT_ALG_HANDLE, BCRYPT_HASH_HANDLE *, PUCHAR, ULONG, PUCHAR, ULONG, ULONG);
typedef NTSTATUS (WINAPI *pfnBCryptHashData)(BCRYPT_HASH_HANDLE, PUCHAR, ULONG, ULONG);
typedef NTSTATUS (WINAPI *pfnBCryptFinishHash)(BCRYPT_HASH_HANDLE, PUCHAR, ULONG, ULONG);
typedef NTSTATUS (WINAPI *pfnBCryptDestroyHash)(BCRYPT_HASH_HANDLE);

static bool verify_pe_and_sha256(const wchar_t *file_path, const char *expected_sha256,
                                 wchar_t *err_msg, size_t err_chars) {
    HANDLE hFile = CreateFileW(file_path, GENERIC_READ, FILE_SHARE_READ, NULL,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (hFile == INVALID_HANDLE_VALUE) {
        swprintf(err_msg, err_chars, L"Could not read downloaded file for verification (error %lu).", GetLastError());
        return false;
    }

    LARGE_INTEGER liSize;
    if (!GetFileSizeEx(hFile, &liSize) || liSize.QuadPart < (LONGLONG)MIN_UPDATE_BINARY_BYTES) {
        CloseHandle(hFile);
        swprintf(err_msg, err_chars, L"Downloaded file is unexpectedly small or incomplete.");
        return false;
    }

    unsigned char mz[2] = {0, 0};
    DWORD readBytes = 0;
    if (!ReadFile(hFile, mz, 2, &readBytes, NULL) || readBytes != 2 || mz[0] != 'M' || mz[1] != 'Z') {
        CloseHandle(hFile);
        swprintf(err_msg, err_chars, L"Downloaded file is not a valid Windows executable.");
        return false;
    }

    if (!expected_sha256 || !expected_sha256[0]) {
        CloseHandle(hFile);
        daemon_log("updater: PE header verified (no SHA-256 digest published for asset)");
        return true;
    }

    SetFilePointer(hFile, 0, NULL, FILE_BEGIN);

    HMODULE hBcrypt = LoadLibraryW(L"bcrypt.dll");
    if (!hBcrypt) {
        CloseHandle(hFile);
        swprintf(err_msg, err_chars, L"Could not load bcrypt.dll to verify checksum (error %lu).", GetLastError());
        return false;
    }

    pfnBCryptOpenAlgorithmProvider  fnOpen   = (pfnBCryptOpenAlgorithmProvider)(void *)GetProcAddress(hBcrypt, "BCryptOpenAlgorithmProvider");
    pfnBCryptCloseAlgorithmProvider fnClose  = (pfnBCryptCloseAlgorithmProvider)(void *)GetProcAddress(hBcrypt, "BCryptCloseAlgorithmProvider");
    pfnBCryptCreateHash             fnCreate = (pfnBCryptCreateHash)(void *)GetProcAddress(hBcrypt, "BCryptCreateHash");
    pfnBCryptHashData               fnHash   = (pfnBCryptHashData)(void *)GetProcAddress(hBcrypt, "BCryptHashData");
    pfnBCryptFinishHash             fnFinish = (pfnBCryptFinishHash)(void *)GetProcAddress(hBcrypt, "BCryptFinishHash");
    pfnBCryptDestroyHash            fnDestroy = (pfnBCryptDestroyHash)(void *)GetProcAddress(hBcrypt, "BCryptDestroyHash");

    if (!fnOpen || !fnClose || !fnCreate || !fnHash || !fnFinish || !fnDestroy) {
        FreeLibrary(hBcrypt);
        CloseHandle(hFile);
        swprintf(err_msg, err_chars, L"Required SHA-256 verification functions were not found.");
        return false;
    }

    BCRYPT_ALG_HANDLE hAlg = NULL;
    BCRYPT_HASH_HANDLE hHash = NULL;
    bool ok = false;
    unsigned char *buf = (unsigned char *)malloc(65536);

    if (buf && fnOpen(&hAlg, BCRYPT_SHA256_ALGORITHM, NULL, 0) == 0 &&
        fnCreate(hAlg, &hHash, NULL, 0, NULL, 0, 0) == 0) {
        bool hash_err = false;
        while (InterlockedCompareExchange(&g_abortUpdate, 0, 0) == 0) {
            DWORD got = 0;
            if (!ReadFile(hFile, buf, 65536, &got, NULL)) {
                hash_err = true;
                break;
            }
            if (got == 0) break;
            if (fnHash(hHash, buf, got, 0) != 0) {
                hash_err = true;
                break;
            }
        }
        if (!hash_err && InterlockedCompareExchange(&g_abortUpdate, 0, 0) == 0) {
            unsigned char digest[32];
            if (fnFinish(hHash, digest, sizeof(digest), 0) == 0) {
                char actual_hex[65];
                for (int i = 0; i < 32; i++) {
                    sprintf(actual_hex + (i * 2), "%02x", digest[i]);
                }
                actual_hex[64] = '\0';
                unsigned char diff = 0;
                for (int i = 0; i < 64; i++) {
                    diff |= (unsigned char)(tolower((unsigned char)actual_hex[i]) ^
                                            tolower((unsigned char)expected_sha256[i]));
                }
                if (diff == 0) {
                    ok = true;
                    daemon_log("updater: SHA-256 checksum verified");
                } else {
                    daemon_log("updater: SHA-256 mismatch (expected=%s actual=%s)", expected_sha256, actual_hex);
                    swprintf(err_msg, err_chars,
                             L"Update verification failed (SHA-256 checksum mismatch). The downloaded file was deleted.");
                }
            }
        }
    }

    if (!ok && err_msg[0] == L'\0') {
        swprintf(err_msg, err_chars, L"Failed to compute SHA-256 checksum for downloaded update.");
    }

    if (buf) free(buf);
    if (hHash) fnDestroy(hHash);
    if (hAlg) fnClose(hAlg, 0);
    FreeLibrary(hBcrypt);
    CloseHandle(hFile);
    return ok;
}

static DWORD WINAPI InstallWorkerThread(LPVOID lpParam) {
    InstallThreadCtx *ctx = (InstallThreadCtx *)lpParam;
    HWND hNotify = ctx->hNotifyWnd;

    UpdateInstallResult *res = (UpdateInstallResult *)calloc(1, sizeof(UpdateInstallResult));
    if (!res) {
        free(ctx);
        InterlockedExchange(&g_isInstalling, 0);
        return 0;
    }
    res->is_installer = ctx->is_installer;
    settings_copy_str(res->version, sizeof(res->version), ctx->version);
    settings_copy_str(res->release_page_url, sizeof(res->release_page_url),
                      ctx->release_page_url[0] ? ctx->release_page_url : DEFAULT_RELEASES_URL);

    HMODULE hWinHttp = NULL;
    pfnWinHttpCloseHandle fnClose = NULL;
    HINTERNET hSession = NULL, hConnect = NULL, hRequest = NULL;
    HANDLE hOutFile = INVALID_HANDLE_VALUE;
    wchar_t targetPath[MAX_PATH] = L"";
    bool createdFile = false;

    if (!updater_is_allowed_download_url(ctx->download_url)) {
        swprintf(res->error_msg, 384, L"Update download URL was rejected (must be HTTPS on GitHub).");
        goto done;
    }

    if (ctx->is_installer) {
        wchar_t tempDir[MAX_PATH];
        DWORD tdLen = GetTempPathW(MAX_PATH, tempDir);
        if (tdLen == 0 || tdLen >= MAX_PATH) {
            swprintf(res->error_msg, 384, L"Could not locate Windows temp folder (error %lu).", GetLastError());
            goto done;
        }
        wchar_t safeVer[32];
        sanitize_version_for_filename(ctx->version, safeVer, 32);
        int n = _snwprintf(targetPath, MAX_PATH, L"%lsSmartTaskbar_Update_%ls_Setup.exe", tempDir, safeVer);
        if (n <= 0 || n >= MAX_PATH) {
            swprintf(res->error_msg, 384, L"Temporary installer path is too long.");
            goto done;
        }
    } else {
        wchar_t exePath[MAX_PATH];
        DWORD len = GetModuleFileNameW(NULL, exePath, MAX_PATH);
        if (len == 0 || len >= MAX_PATH) {
            swprintf(res->error_msg, 384, L"Could not determine current executable path.");
            goto done;
        }
        int n = _snwprintf(targetPath, MAX_PATH, L"%ls.new", exePath);
        if (n <= 0 || n >= MAX_PATH) {
            swprintf(res->error_msg, 384, L"Target update path is too long.");
            goto done;
        }
    }

    hOutFile = CreateFileW(targetPath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hOutFile == INVALID_HANDLE_VALUE) {
        DWORD err = GetLastError();
        if (!ctx->is_installer && err == ERROR_ACCESS_DENIED) {
            swprintf(res->error_msg, 384,
                     L"This folder is not writable without administrator permissions. Move the portable app to a writable folder or download the update manually.");
        } else {
            swprintf(res->error_msg, 384, L"Could not create temporary update file (error %lu).", err);
        }
        goto done;
    }
    createdFile = true;

    hWinHttp = LoadLibraryW(L"winhttp.dll");
    if (!hWinHttp) {
        swprintf(res->error_msg, 384, L"Failed to load winhttp.dll (error %lu).", GetLastError());
        goto done;
    }

    pfnWinHttpOpen               fnOpen      = (pfnWinHttpOpen)(void *)GetProcAddress(hWinHttp, "WinHttpOpen");
    pfnWinHttpSetTimeouts        fnTimeouts  = (pfnWinHttpSetTimeouts)(void *)GetProcAddress(hWinHttp, "WinHttpSetTimeouts");
    pfnWinHttpSetOption          fnSetOpt    = (pfnWinHttpSetOption)(void *)GetProcAddress(hWinHttp, "WinHttpSetOption");
    pfnWinHttpCrackUrl           fnCrack     = (pfnWinHttpCrackUrl)(void *)GetProcAddress(hWinHttp, "WinHttpCrackUrl");
    pfnWinHttpConnect            fnConnect   = (pfnWinHttpConnect)(void *)GetProcAddress(hWinHttp, "WinHttpConnect");
    pfnWinHttpOpenRequest        fnOpenReq   = (pfnWinHttpOpenRequest)(void *)GetProcAddress(hWinHttp, "WinHttpOpenRequest");
    pfnWinHttpSendRequest        fnSendReq   = (pfnWinHttpSendRequest)(void *)GetProcAddress(hWinHttp, "WinHttpSendRequest");
    pfnWinHttpReceiveResponse    fnRecvResp  = (pfnWinHttpReceiveResponse)(void *)GetProcAddress(hWinHttp, "WinHttpReceiveResponse");
    pfnWinHttpQueryHeaders       fnQueryHdr  = (pfnWinHttpQueryHeaders)(void *)GetProcAddress(hWinHttp, "WinHttpQueryHeaders");
    pfnWinHttpQueryDataAvailable fnQueryAvail = (pfnWinHttpQueryDataAvailable)(void *)GetProcAddress(hWinHttp, "WinHttpQueryDataAvailable");
    pfnWinHttpReadData           fnReadData  = (pfnWinHttpReadData)(void *)GetProcAddress(hWinHttp, "WinHttpReadData");
    fnClose                                  = (pfnWinHttpCloseHandle)(void *)GetProcAddress(hWinHttp, "WinHttpCloseHandle");

    if (!fnOpen || !fnTimeouts || !fnSetOpt || !fnCrack || !fnConnect || !fnOpenReq ||
        !fnSendReq || !fnRecvResp || !fnQueryHdr || !fnQueryAvail || !fnReadData || !fnClose) {
        swprintf(res->error_msg, 384, L"Required WinHTTP functions were not found.");
        goto done;
    }

    wchar_t urlW[512];
    utf8_to_wide(ctx->download_url, urlW, 512);

    wchar_t hostW[256] = L"";
    wchar_t pathW[512] = L"";
    wchar_t extraW[512] = L"";
    URL_COMPONENTS uc;
    memset(&uc, 0, sizeof(uc));
    uc.dwStructSize = sizeof(uc);
    uc.lpszHostName = hostW;
    uc.dwHostNameLength = 256;
    uc.lpszUrlPath = pathW;
    uc.dwUrlPathLength = 512;
    uc.lpszExtraInfo = extraW;
    uc.dwExtraInfoLength = 512;

    if (!fnCrack(urlW, 0, 0, &uc) || uc.nScheme != INTERNET_SCHEME_HTTPS) {
        swprintf(res->error_msg, 384, L"Invalid HTTPS download URL.");
        goto done;
    }

    wchar_t fullPathW[1024];
    _snwprintf(fullPathW, 1024, L"%ls%ls", pathW, extraW);
    fullPathW[1023] = L'\0';

    hSession = fnOpen(L"SmartTaskbar-App",
                      WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                      WINHTTP_NO_PROXY_NAME,
                      WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) {
        swprintf(res->error_msg, 384, L"WinHttpOpen failed (error %lu).", GetLastError());
        goto done;
    }

    fnTimeouts(hSession, 10000, 10000, 10000, 30000);
    DWORD redirPolicy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    fnSetOpt(hSession, WINHTTP_OPTION_REDIRECT_POLICY, &redirPolicy, sizeof(redirPolicy));

    if (InterlockedCompareExchange(&g_abortUpdate, 0, 0) != 0) goto done;

    hConnect = fnConnect(hSession, hostW, uc.nPort, 0);
    if (!hConnect) {
        swprintf(res->error_msg, 384, L"Could not connect to GitHub (error %lu).", GetLastError());
        goto done;
    }

    hRequest = fnOpenReq(hConnect, L"GET", fullPathW, NULL, WINHTTP_NO_REFERER,
                         WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!hRequest) {
        swprintf(res->error_msg, 384, L"Failed to create download request (error %lu).", GetLastError());
        goto done;
    }

    BOOL ok = fnSendReq(hRequest, L"Accept: application/octet-stream\r\n",
                        (DWORD)-1L, WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
    if (ok && InterlockedCompareExchange(&g_abortUpdate, 0, 0) == 0) {
        ok = fnRecvResp(hRequest, NULL);
    }

    DWORD statusCode = 0;
    DWORD statusSize = sizeof(statusCode);
    if (ok) {
        fnQueryHdr(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                   WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX);
    }
    if (!ok || statusCode < 200 || statusCode >= 300) {
        if (!ok) {
            swprintf(res->error_msg, 384, L"Failed to download update (error %lu).", GetLastError());
        } else {
            swprintf(res->error_msg, 384, L"GitHub returned HTTP %lu while downloading the update.", statusCode);
        }
        goto done;
    }

    wchar_t lenBuf[32] = L"";
    DWORD lenBufSize = sizeof(lenBuf);
    if (fnQueryHdr(hRequest, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX,
                   lenBuf, &lenBufSize, WINHTTP_NO_HEADER_INDEX)) {
        unsigned __int64 contentLen = _wcstoui64(lenBuf, NULL, 10);
        if (contentLen > MAX_UPDATE_DOWNLOAD_BYTES) {
            swprintf(res->error_msg, 384, L"Update file exceeds the maximum allowed size.");
            goto done;
        }
    }

    unsigned char *chunk = (unsigned char *)malloc(65536);
    if (!chunk) {
        swprintf(res->error_msg, 384, L"Out of memory while downloading update.");
        goto done;
    }

    unsigned __int64 totalWritten = 0;
    bool writeFailed = false;
    DWORD dwAvail = 0;
    while (InterlockedCompareExchange(&g_abortUpdate, 0, 0) == 0) {
        dwAvail = 0;
        if (!fnQueryAvail(hRequest, &dwAvail)) {
            writeFailed = true;
            swprintf(res->error_msg, 384, L"Network error while downloading update (error %lu).", GetLastError());
            break;
        }
        if (dwAvail == 0) break;

        DWORD toRead = (dwAvail > 65536) ? 65536 : dwAvail;
        DWORD dwRead = 0;
        if (!fnReadData(hRequest, chunk, toRead, &dwRead)) {
            writeFailed = true;
            swprintf(res->error_msg, 384, L"Failed reading update data (error %lu).", GetLastError());
            break;
        }
        if (dwRead == 0) break;

        totalWritten += (unsigned __int64)dwRead;
        if (totalWritten > MAX_UPDATE_DOWNLOAD_BYTES) {
            writeFailed = true;
            swprintf(res->error_msg, 384, L"Downloaded update exceeded the maximum allowed size.");
            break;
        }

        DWORD dwWritten = 0;
        if (!WriteFile(hOutFile, chunk, dwRead, &dwWritten, NULL) || dwWritten != dwRead) {
            writeFailed = true;
            swprintf(res->error_msg, 384, L"Failed writing update file to disk (error %lu).", GetLastError());
            break;
        }
    }
    free(chunk);

    CloseHandle(hOutFile);
    hOutFile = INVALID_HANDLE_VALUE;

    if (writeFailed || InterlockedCompareExchange(&g_abortUpdate, 0, 0) != 0) {
        goto done;
    }

    if (!verify_pe_and_sha256(targetPath, ctx->expected_sha256, res->error_msg, 384)) {
        goto done;
    }

    wcsncpy(res->temp_path, targetPath, MAX_PATH - 1);
    res->temp_path[MAX_PATH - 1] = L'\0';
    res->download_ok = true;
    daemon_log("updater: downloaded v%s (%llu bytes) to %ls",
               ctx->version, totalWritten, targetPath);

done:
    if (hOutFile != INVALID_HANDLE_VALUE) CloseHandle(hOutFile);
    if (!res->download_ok && createdFile && targetPath[0]) {
        DeleteFileW(targetPath);
    }
    if (fnClose) {
        if (hRequest) fnClose(hRequest);
        if (hConnect) fnClose(hConnect);
        if (hSession) fnClose(hSession);
    }
    if (hWinHttp) FreeLibrary(hWinHttp);
    free(ctx);

    if (InterlockedCompareExchange(&g_abortUpdate, 0, 0) != 0 ||
        !hNotify || !IsWindow(hNotify) ||
        !PostMessageW(hNotify, WM_APP_UPDATE_INSTALL_DONE, 0, (LPARAM)res)) {
        if (res->temp_path[0]) DeleteFileW(res->temp_path);
        free(res);
        InterlockedExchange(&g_isInstalling, 0);
    }
    return 0;
}

static void start_install_async(HWND hDaemonWnd, const UpdateCheckResult *checkRes, bool auto_mode) {
    if (!hDaemonWnd || !checkRes || !checkRes->download_url[0]) return;
    if (InterlockedCompareExchange(&g_isInstalling, 1, 0) != 0) {
        return;
    }

    if (g_hInstallThread) {
        CloseHandle(g_hInstallThread);
        g_hInstallThread = NULL;
    }

    InstallThreadCtx *ctx = (InstallThreadCtx *)calloc(1, sizeof(InstallThreadCtx));
    if (!ctx) {
        InterlockedExchange(&g_isInstalling, 0);
        return;
    }
    ctx->hNotifyWnd = hDaemonWnd;
    ctx->is_installer = checkRes->is_installer;
    settings_copy_str(ctx->version, sizeof(ctx->version), checkRes->latest_version);
    settings_copy_str(ctx->download_url, sizeof(ctx->download_url), checkRes->download_url);
    settings_copy_str(ctx->expected_sha256, sizeof(ctx->expected_sha256), checkRes->expected_sha256);
    settings_copy_str(ctx->release_page_url, sizeof(ctx->release_page_url), checkRes->release_page_url);
    g_installIsAuto = auto_mode;

    if (!auto_mode) {
        wchar_t verW[32], msg[256];
        utf8_to_wide(checkRes->latest_version, verW, 32);
        swprintf(msg, 256, L"Downloading SmartTaskbar++ v%ls...", verW);
        tray_show_update_balloon(L"Updating SmartTaskbar++", msg);
    }

    HANDLE hThread = CreateThread(NULL, 0, InstallWorkerThread, ctx, 0, NULL);
    if (hThread) {
        g_hInstallThread = hThread;
    } else {
        free(ctx);
        g_installIsAuto = false;
        InterlockedExchange(&g_isInstalling, 0);
        if (!auto_mode) {
            open_url_in_browser(NULL, checkRes->release_page_url);
        }
    }
}

static bool perform_portable_swap(const wchar_t *new_path, wchar_t *err_msg, size_t err_chars) {
    wchar_t exePath[MAX_PATH];
    DWORD len = GetModuleFileNameW(NULL, exePath, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        swprintf(err_msg, err_chars, L"Could not determine current executable path.");
        return false;
    }

    wchar_t oldPath[MAX_PATH];
    int n = _snwprintf(oldPath, MAX_PATH, L"%ls.old", exePath);
    if (n <= 0 || n >= MAX_PATH) {
        swprintf(err_msg, err_chars, L"Backup executable path is too long.");
        return false;
    }

    DeleteFileW(oldPath);

    if (!MoveFileExW(exePath, oldPath, MOVEFILE_REPLACE_EXISTING)) {
        swprintf(err_msg, err_chars, L"Could not replace the running executable (error %lu).", GetLastError());
        return false;
    }

    if (!MoveFileExW(new_path, exePath, MOVEFILE_REPLACE_EXISTING)) {
        DWORD moveErr = GetLastError();
        MoveFileExW(oldPath, exePath, MOVEFILE_REPLACE_EXISTING);
        swprintf(err_msg, err_chars, L"Could not move the new executable into place (error %lu).", moveErr);
        return false;
    }

    wchar_t cmdLine[MAX_PATH + 64];
    _snwprintf(cmdLine, MAX_PATH + 64, L"\"%ls\" --silent --after-update", exePath);
    cmdLine[MAX_PATH + 63] = L'\0';

    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    memset(&pi, 0, sizeof(pi));

    if (!CreateProcessW(exePath, cmdLine, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        DWORD procErr = GetLastError();
        /* Roll back cleanly so the user's installation remains intact */
        MoveFileExW(exePath, new_path, MOVEFILE_REPLACE_EXISTING);
        MoveFileExW(oldPath, exePath, MOVEFILE_REPLACE_EXISTING);
        swprintf(err_msg, err_chars, L"Could not start the updated version (error %lu).", procErr);
        return false;
    }

    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

static void execute_verified_install(HWND hDaemonWnd, HWND hSettingsWnd, UpdateInstallResult *res, bool auto_mode) {
    HWND hOwner = (hSettingsWnd && IsWindow(hSettingsWnd)) ? hSettingsWnd : NULL;
    UINT flags = hOwner ? 0 : (MB_SETFOREGROUND | MB_TOPMOST);
    bool reopen_settings = (hOwner != NULL);

    if (res->is_installer) {
        wchar_t tempDir[MAX_PATH] = L"";
        GetTempPathW(MAX_PATH, tempDir);
        wchar_t params[MAX_PATH + 256];
        if (tempDir[0]) {
            _snwprintf(params, MAX_PATH + 256,
                       L"/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /CLOSEAPPLICATIONS /FORCECLOSEAPPLICATIONS /RELAUNCH=1 /LOG=\"%lsSmartTaskbar_Update.log\"",
                       tempDir);
        } else {
            wcscpy(params,
                   L"/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /CLOSEAPPLICATIONS /FORCECLOSEAPPLICATIONS /RELAUNCH=1");
        }
        params[MAX_PATH + 255] = L'\0';

        if (reopen_settings) {
            write_reopen_settings_flag(settings_ui_get_active_tab());
        } else {
            delete_reopen_settings_flag();
        }

        SHELLEXECUTEINFOW sei;
        memset(&sei, 0, sizeof(sei));
        sei.cbSize = sizeof(sei);
        sei.fMask = SEE_MASK_FLAG_NO_UI;
        sei.hwnd = hOwner;
        sei.lpVerb = L"runas";
        sei.lpFile = res->temp_path;
        sei.lpParameters = params;
        sei.nShow = SW_SHOWNORMAL;

        if (ShellExecuteExW(&sei)) {
            daemon_log("updater: launched silent installer %ls for v%s, exiting daemon",
                       res->temp_path, res->version);
            free(res);
            if (hDaemonWnd && IsWindow(hDaemonWnd)) {
                PostMessageW(hDaemonWnd, WM_CLOSE, 0, 0);
            }
            return;
        }

        if (reopen_settings) delete_reopen_settings_flag();
        DWORD err = GetLastError();
        DeleteFileW(res->temp_path);

        if (err == ERROR_CANCELLED) {
            daemon_log("updater: user cancelled UAC prompt for v%s; staying on current version", res->version);
            settings_copy_str(g_autoInstallDeclinedVer, sizeof(g_autoInstallDeclinedVer), res->version);
            g_balloonNotifiedVer[0] = '\0';
            if (!auto_mode && !g_promptOpen) {
                g_promptOpen = true;
                MessageBoxW(hOwner,
                            L"Update cancelled. SmartTaskbar++ is still running the current version.\n\n"
                            L"You can install the update anytime from Settings.",
                            L"Update Cancelled", MB_OK | MB_ICONINFORMATION | flags);
                g_promptOpen = false;
            }
        } else {
            daemon_log("updater: ShellExecuteExW(runas) failed (error %lu)", err);
            if (auto_mode) {
                settings_copy_str(g_autoInstallDeclinedVer, sizeof(g_autoInstallDeclinedVer), res->version);
            } else if (!g_promptOpen) {
                g_promptOpen = true;
                wchar_t msg[512];
                swprintf(msg, 512,
                         L"Could not start the installer (Windows error %lu).\n"
                         L"SmartTaskbar++ is still running the current version.\n\n"
                         L"Would you like to open the download page in your browser instead?",
                         err);
                int ans = MessageBoxW(hOwner, msg, L"Update Failed", MB_YESNO | MB_ICONWARNING | flags);
                g_promptOpen = false;
                if (ans == IDYES) {
                    open_url_in_browser(hOwner, res->release_page_url);
                }
            }
        }
        free(res);
        return;
    }

    /* Portable self-swap */
    if (reopen_settings) {
        write_reopen_settings_flag(settings_ui_get_active_tab());
    } else {
        delete_reopen_settings_flag();
    }
    wchar_t swapErr[384] = L"";
    if (perform_portable_swap(res->temp_path, swapErr, 384)) {
        daemon_log("updater: portable self-swap succeeded for v%s, exiting daemon", res->version);
        free(res);
        if (hDaemonWnd && IsWindow(hDaemonWnd)) {
            PostMessageW(hDaemonWnd, WM_CLOSE, 0, 0);
        }
        return;
    }

    if (reopen_settings) delete_reopen_settings_flag();
    DeleteFileW(res->temp_path);
    daemon_log("updater: portable self-swap failed: %ls", swapErr);
    if (auto_mode) {
        settings_copy_str(g_autoInstallDeclinedVer, sizeof(g_autoInstallDeclinedVer), res->version);
    } else if (!g_promptOpen) {
        g_promptOpen = true;
        wchar_t msg[640];
        swprintf(msg, 640,
                 L"Could not finish updating in place. SmartTaskbar++ is still running the current version.\n\n%ls\n\n"
                 L"Would you like to open the download page in your browser instead?",
                 swapErr[0] ? swapErr : L"Unknown error.");
        int ans = MessageBoxW(hOwner, msg, L"Update Failed", MB_YESNO | MB_ICONWARNING | flags);
        g_promptOpen = false;
        if (ans == IDYES) {
            open_url_in_browser(hOwner, res->release_page_url);
        }
    }
    free(res);
}

void updater_handle_install_result(HWND hDaemonWnd, HWND hSettingsWnd, UpdateInstallResult *res) {
    bool auto_mode = g_installIsAuto;
    g_installIsAuto = false;
    InterlockedExchange(&g_isInstalling, 0);
    if (!res) return;

    HWND hOwner = (hSettingsWnd && IsWindow(hSettingsWnd)) ? hSettingsWnd : NULL;
    UINT flags = hOwner ? 0 : (MB_SETFOREGROUND | MB_TOPMOST);

    if (!res->download_ok) {
        if (res->temp_path[0]) DeleteFileW(res->temp_path);
        daemon_log("updater: install download/verify failed: %ls", res->error_msg);
        if (auto_mode) {
            settings_copy_str(g_autoInstallDeclinedVer, sizeof(g_autoInstallDeclinedVer), res->version);
        } else if (!g_promptOpen) {
            g_promptOpen = true;
            wchar_t msg[640];
            swprintf(msg, 640,
                     L"Could not prepare the update. SmartTaskbar++ is still running the current version.\n\n%ls\n\n"
                     L"Would you like to open the download page in your browser instead?",
                     res->error_msg[0] ? res->error_msg : L"Unknown error.");
            int ans = MessageBoxW(hOwner, msg, L"Update Failed", MB_YESNO | MB_ICONWARNING | flags);
            g_promptOpen = false;
            if (ans == IDYES) {
                open_url_in_browser(hOwner, res->release_page_url);
            }
        }
        free(res);
        return;
    }

    /* If an auto-install installer finished downloading while user became busy, defer UAC */
    if (auto_mode && res->is_installer && is_user_busy_or_fullscreen()) {
        if (g_deferredInstall) {
            if (g_deferredInstall->temp_path[0]) DeleteFileW(g_deferredInstall->temp_path);
            free(g_deferredInstall);
        }
        g_deferredInstall = res;
        g_pendingNeedsFlush = true;
        daemon_refresh_update_badge();
        daemon_log("updater: deferred auto-install UAC for v%s until user is not busy", res->version);
        return;
    }

    execute_verified_install(hDaemonWnd, hSettingsWnd, res, auto_mode);
    daemon_refresh_update_badge();
}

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
    settings_copy_str(res->release_page_url, sizeof(res->release_page_url), DEFAULT_RELEASES_URL);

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

    const char *html_url = json_get_string_member(root, "html_url", "");
    if (*html_url && updater_is_allowed_download_url(html_url) &&
        strlen(html_url) < sizeof(res->release_page_url)) {
        settings_copy_str(res->release_page_url, sizeof(res->release_page_url), html_url);
    }

    if (updater_is_newer_version_ex(trimmed, APP_VERSION_A, include_pre)) {
        res->update_available = true;
        JsonValue *assets = json_object_get(root, "assets");
        if (assets && assets->type == JSON_ARRAY && assets->u.arr.count > 0) {
            size_t count = assets->u.arr.count;
            const char **names = (const char **)calloc(count, sizeof(const char *));
            if (names) {
                for (size_t i = 0; i < count; i++) {
                    names[i] = json_get_string_member(assets->u.arr.items[i], "name", "");
                }
                int picked = -1;
                bool is_inst = false;
                if (updater_select_asset(names, count, updater_is_installed_mode(), &picked, &is_inst) &&
                    picked >= 0 && (size_t)picked < count) {
                    JsonValue *a = assets->u.arr.items[picked];
                    const char *dl = json_get_string_member(a, "browser_download_url", "");
                    if (updater_is_allowed_download_url(dl) && strlen(dl) < sizeof(res->download_url)) {
                        settings_copy_str(res->download_url, sizeof(res->download_url), dl);
                        res->is_installer = is_inst;
                        const char *digest = json_get_string_member(a, "digest", "");
                        if (*digest) {
                            updater_parse_sha256_digest(digest, res->expected_sha256);
                        }
                    }
                }
                free(names);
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

bool updater_is_installing(void) {
    return InterlockedCompareExchange(&g_isInstalling, 0, 0) != 0;
}

bool updater_ms_until_next_check(const AppSettings *settings, ULONGLONG *out_ms) {
    if (out_ms) *out_ms = 0;
    if (!settings || !settings->check_for_updates) return false;

    ULONGLONG threshold_sec = 86400ULL;
    switch (settings->update_frequency) {
        case UPDATE_FREQ_HOUR:  threshold_sec = 3600ULL; break;
        case UPDATE_FREQ_DAY:   threshold_sec = 86400ULL; break;
        case UPDATE_FREQ_WEEK:  threshold_sec = 7ULL * 86400ULL; break;
        case UPDATE_FREQ_MONTH: threshold_sec = 30ULL * 86400ULL; break;
    }

    FILETIME ft_last;
    if (!settings_parse_iso_to_filetime_utc(settings->last_update_check, &ft_last)) {
        return true; /* Never checked / invalid timestamp -> due immediately */
    }

    FILETIME ft_now;
    GetSystemTimeAsFileTime(&ft_now);

    ULARGE_INTEGER u_last, u_now;
    u_last.LowPart = ft_last.dwLowDateTime;
    u_last.HighPart = ft_last.dwHighDateTime;
    u_now.LowPart = ft_now.dwLowDateTime;
    u_now.HighPart = ft_now.dwHighDateTime;

    ULONGLONG threshold_100ns = threshold_sec * 10000000ULL;
    if (u_now.QuadPart < u_last.QuadPart) {
        /* Clock moved backwards: wait one normal interval instead of getting stuck */
        if (out_ms) *out_ms = threshold_sec * 1000ULL;
        return true;
    }

    ULONGLONG elapsed_100ns = u_now.QuadPart - u_last.QuadPart;
    if (elapsed_100ns >= threshold_100ns) {
        return true; /* Overdue -> check immediately */
    }

    ULONGLONG rem_ms = (threshold_100ns - elapsed_100ns + 9999ULL) / 10000ULL;
    if (rem_ms < 1000ULL) rem_ms = 1000ULL;
    if (out_ms) *out_ms = rem_ms;
    return true;
}

bool updater_should_check_now(const AppSettings *settings) {
    ULONGLONG wait_ms = 0;
    return updater_ms_until_next_check(settings, &wait_ms) && wait_ms == 0;
}

void updater_check_async(HWND hDaemonWnd, bool manual_check, AppSettings *settings) {
    if (!hDaemonWnd || !settings) return;
    if (g_promptOpen || updater_is_installing()) {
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
    if (!res || g_promptOpen || updater_is_installing()) return;
    g_promptOpen = true;

    UINT flags = hOwner ? 0 : (MB_SETFOREGROUND | MB_TOPMOST);
    wchar_t verW[32], bodyW[512];
    utf8_to_wide(res->latest_version, verW, 32);
    utf8_to_wide(res->body, bodyW, 512);

    const wchar_t *installNote = res->is_installer
        ? L"Yes: Download and install now (you'll see a Windows admin prompt, then SmartTaskbar++ will restart automatically)"
        : L"Yes: Download, replace in place, and restart automatically";

    wchar_t prompt[1152];
    swprintf(prompt, 1152,
             L"A new version (v%ls) is available!\n\nChanges:\n%.360ls\n\n"
             L"%ls\nNo: Skip v%ls\nCancel: Remind me later",
             verW, bodyW[0] ? bodyW : L"(See release notes on GitHub)", installNote, verW);

    int ans = MessageBoxW(hOwner, prompt, L"SmartTaskbar++ Update Available",
                          MB_YESNOCANCEL | MB_ICONINFORMATION | flags);
    if (InterlockedCompareExchange(&g_abortUpdate, 0, 0) != 0 || (hDaemonWnd && !IsWindow(hDaemonWnd))) {
        g_promptOpen = false;
        return;
    }

    if (ans == IDYES) {
        start_install_async(hDaemonWnd, res, false);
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
    g_pendingNeedsFlush = (res != NULL);
    daemon_refresh_update_badge();
}

static void try_notify_pending(HWND hDaemonWnd, HWND hSettingsWnd, AppSettings *settings) {
    if (updater_is_installing()) return;

    if (g_deferredInstall) {
        if (!is_user_busy_or_fullscreen()) {
            UpdateInstallResult *ready = g_deferredInstall;
            g_deferredInstall = NULL;
            g_pendingNeedsFlush = false;
            daemon_log("updater: launching deferred auto-install for v%s", ready->version);
            execute_verified_install(hDaemonWnd, hSettingsWnd, ready, true);
        }
        return;
    }

    if (!g_pendingUpdate) {
        g_pendingNeedsFlush = false;
        return;
    }

    bool show_notify = true;
    bool auto_install = false;
    bool skipped = false;
    if (settings) {
        settings_lock();
        show_notify = settings->show_update_notification;
        auto_install = settings->auto_install_updates;
        skipped = (settings->skipped_version[0] &&
                   _stricmp(skip_v_prefix(settings->skipped_version), g_pendingUpdate->latest_version) == 0);
        settings_unlock();
    }

    if (skipped) {
        free(g_pendingUpdate);
        g_pendingUpdate = NULL;
        g_pendingNeedsFlush = false;
        daemon_refresh_update_badge();
        return;
    }

    if (auto_install && _stricmp(g_autoInstallDeclinedVer, g_pendingUpdate->latest_version) != 0) {
        if (is_user_busy_or_fullscreen()) {
            g_pendingNeedsFlush = true;
            return;
        }
        UpdateCheckResult *toInstall = g_pendingUpdate;
        g_pendingUpdate = NULL;
        g_pendingNeedsFlush = false;
        daemon_log("updater: starting auto-install for v%s", toInstall->latest_version);
        start_install_async(hDaemonWnd, toInstall, true);
        free(toInstall);
        return;
    }

    if (!show_notify) {
        g_pendingNeedsFlush = false;
        return;
    }

    if (hSettingsWnd && IsWindow(hSettingsWnd)) return;

    if (_stricmp(g_balloonNotifiedVer, g_pendingUpdate->latest_version) == 0) {
        g_pendingNeedsFlush = false;
        return;
    }
    if (is_user_busy_or_fullscreen()) {
        g_pendingNeedsFlush = true;
        return;
    }

    wchar_t verW[32], msg[256];
    utf8_to_wide(g_pendingUpdate->latest_version, verW, 32);
    swprintf(msg, 256, L"Version v%ls is available. Click this notification to install or skip.", verW);
    if (tray_show_update_balloon(L"SmartTaskbar++ Update Available", msg)) {
        strncpy(g_balloonNotifiedVer, g_pendingUpdate->latest_version, sizeof(g_balloonNotifiedVer) - 1);
        g_balloonNotifiedVer[sizeof(g_balloonNotifiedVer) - 1] = '\0';
        g_pendingNeedsFlush = false;
        daemon_log("updater: showed Windows notification for v%s", g_pendingUpdate->latest_version);
    }
}

bool updater_has_unnotified_pending(void) {
    return g_deferredInstall != NULL || (g_pendingUpdate != NULL && g_pendingNeedsFlush);
}

bool updater_has_available_update(void) {
    return g_deferredInstall != NULL || g_pendingUpdate != NULL;
}

void updater_flush_pending(HWND hDaemonWnd, HWND hSettingsWnd, AppSettings *settings) {
    try_notify_pending(hDaemonWnd, hSettingsWnd, settings);
}

void updater_on_balloon_click(HWND hDaemonWnd, HWND hSettingsWnd, AppSettings *settings) {
    if (g_promptOpen || updater_is_installing()) return;
    if (!g_pendingUpdate) {
        if (hDaemonWnd) PostMessageW(hDaemonWnd, WM_APP_SHOW_SETTINGS, 0, 0);
        return;
    }
    UpdateCheckResult *res = g_pendingUpdate;
    g_pendingUpdate = NULL;
    g_pendingNeedsFlush = false;
    daemon_refresh_update_badge();
    HWND hOwner = (hSettingsWnd && IsWindow(hSettingsWnd)) ? hSettingsWnd : NULL;
    show_update_prompt_dialog(hDaemonWnd, hOwner, settings, res);
    free(res);
}

void updater_cleanup_leftovers(void) {
    wchar_t exePath[MAX_PATH];
    DWORD len = GetModuleFileNameW(NULL, exePath, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        wchar_t oldPath[MAX_PATH];
        int n = _snwprintf(oldPath, MAX_PATH, L"%ls.old", exePath);
        if (n > 0 && n < MAX_PATH) {
            DeleteFileW(oldPath);
        }
        wchar_t newPath[MAX_PATH];
        n = _snwprintf(newPath, MAX_PATH, L"%ls.new", exePath);
        if (n > 0 && n < MAX_PATH) {
            DeleteFileW(newPath);
        }
    }

    wchar_t tempDir[MAX_PATH];
    DWORD tdLen = GetTempPathW(MAX_PATH, tempDir);
    if (tdLen == 0 || tdLen >= MAX_PATH) return;

    wchar_t pattern[MAX_PATH];
    int n = _snwprintf(pattern, MAX_PATH, L"%lsSmartTaskbar_Update_*.exe", tempDir);
    if (n <= 0 || n >= MAX_PATH) return;

    FILETIME ftNow;
    GetSystemTimeAsFileTime(&ftNow);
    ULARGE_INTEGER uNow;
    uNow.LowPart = ftNow.dwLowDateTime;
    uNow.HighPart = ftNow.dwHighDateTime;

    WIN32_FIND_DATAW fd;
    HANDLE hFind = FindFirstFileW(pattern, &fd);
    if (hFind == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        ULARGE_INTEGER uWrite;
        uWrite.LowPart = fd.ftLastWriteTime.dwLowDateTime;
        uWrite.HighPart = fd.ftLastWriteTime.dwHighDateTime;
        /* Only remove stale temp installers older than 10 seconds */
        if (uNow.QuadPart > uWrite.QuadPart && (uNow.QuadPart - uWrite.QuadPart) > 100000000ULL) {
            wchar_t full[MAX_PATH];
            int fn = _snwprintf(full, MAX_PATH, L"%ls%ls", tempDir, fd.cFileName);
            if (fn > 0 && fn < MAX_PATH) {
                DeleteFileW(full);
            }
        }
    } while (FindNextFileW(hFind, &fd));
    FindClose(hFind);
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

    HANDLE hInst = g_hInstallThread;
    g_hInstallThread = NULL;
    bool instJoined = true;
    if (hInst) {
        if (WaitForSingleObject(hInst, 2500) != WAIT_OBJECT_0) {
            instJoined = false;
        }
        CloseHandle(hInst);
    }
    if (instJoined) InterlockedExchange(&g_isInstalling, 0);

    if (g_deferredInstall) {
        if (g_deferredInstall->temp_path[0]) DeleteFileW(g_deferredInstall->temp_path);
        free(g_deferredInstall);
        g_deferredInstall = NULL;
    }
    if (g_pendingUpdate) {
        free(g_pendingUpdate);
        g_pendingUpdate = NULL;
    }
    g_balloonNotifiedVer[0] = '\0';
    g_autoInstallDeclinedVer[0] = '\0';
    g_installIsAuto = false;
    g_pendingNeedsFlush = false;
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
                wchar_t verW[32], msg[320];
                utf8_to_wide(res->latest_version, verW, 32);
                swprintf(msg, 320,
                         L"Version v%ls is available, but no compatible automatic update asset was found.\n\n"
                         L"Would you like to open the release page in your browser?", verW);
                int ans = MessageBoxW(hOwner, msg, L"Update Available", MB_YESNO | MB_ICONINFORMATION | flags);
                g_promptOpen = false;
                if (ans == IDYES) open_url_in_browser(hOwner, res->release_page_url);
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

        if (g_promptOpen || updater_is_installing()) {
            set_pending_update(res);
            return;
        }

        if (res->manual_check || hOwner) {
            if (g_pendingUpdate) {
                free(g_pendingUpdate);
                g_pendingUpdate = NULL;
                g_pendingNeedsFlush = false;
                daemon_refresh_update_badge();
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
            g_pendingNeedsFlush = false;
            daemon_refresh_update_badge();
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
