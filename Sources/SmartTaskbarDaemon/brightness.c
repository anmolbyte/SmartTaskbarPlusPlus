#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#define COBJMACROS
#include <windows.h>
#include <physicalmonitorenumerationapi.h>
#include <lowlevelmonitorconfigurationapi.h>
#include <highlevelmonitorconfigurationapi.h>
#include <wbemcli.h>
#include <ole2.h>
#include <oleauto.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <math.h>
#include "brightness.h"
#include "taskbar_engine.h"
#include "resource.h"

void flyout_update_values(void);
void settings_ui_on_brightness_changed(const char *hardware_id, int brightness);
void daemon_log(const char *fmt, ...);
void daemon_log_error(const char *fmt, ...);

static HWND g_mainHwnd = NULL;
static AppSettings *g_settings = NULL;

static MonitorInfo g_monitors[MAX_APP_MONITORS];
static int g_monitorCount = 0;
static int g_targetBrightness[MAX_APP_MONITORS];
static bool g_pendingWrite[MAX_APP_MONITORS];
static volatile LONG g_monitorGeneration = 0;
static volatile LONG g_lastRefreshNeedsRetry = 0;

bool brightness_needs_retry(void) {
    return InterlockedCompareExchange(&g_lastRefreshNeedsRetry, 0, 0) != 0;
}

typedef struct {
    bool has_contrast_cache;
    int cached_contrast;
    DWORD contrast_max;
    ULONGLONG last_contrast_ms;
    bool pending_contrast;
    bool contrast_is_set;
    int pending_contrast_val;

    bool has_volume_cache;
    int cached_volume;
    DWORD volume_max;
    ULONGLONG last_volume_ms;
    bool pending_volume;
    bool volume_is_set;
    int pending_volume_val;

    bool has_power_cache;
    int cached_power;
    bool pending_power;
    int pending_power_action;
    int pending_power_val;

    bool pending_input;
    int pending_input_val;
} DdcExtraState;

static DdcExtraState g_extra[MAX_APP_MONITORS];

static bool g_idleDimmed = false;
static char g_idleSavedIds[MAX_APP_MONITORS][128];
static int g_idleSavedBri[MAX_APP_MONITORS];
static int g_idleSavedCount = 0;

static PHYSICAL_MONITOR g_allocatedPhys[MAX_APP_MONITORS * 4];
static DWORD g_allocatedPhysCount = 0;

static HANDLE g_hWorkerThread = NULL;
static HANDLE g_hWmiEventThread = NULL;
static HANDLE g_hWriteEvent = NULL;
static volatile LONG g_workerStop = 0;

static CRITICAL_SECTION g_cs;       /* Protects g_monitors, g_monitorCount, targets, pending flags */
static CRITICAL_SECTION g_physLock; /* Protects g_allocatedPhys & active DDC/CI / WMI hardware calls */
static CRITICAL_SECTION g_refreshLock; /* Serializes monitor refresh calls */
static INIT_ONCE g_briLocksOnce = INIT_ONCE_STATIC_INIT;

static BOOL CALLBACK init_bri_locks_cb(PINIT_ONCE InitOnce, PVOID Parameter, PVOID *lpContext) {
    (void)InitOnce; (void)Parameter; (void)lpContext;
    InitializeCriticalSection(&g_cs);
    InitializeCriticalSection(&g_physLock);
    InitializeCriticalSection(&g_refreshLock);
    return TRUE;
}

static void ensure_bri_locks(void) {
    InitOnceExecuteOnce(&g_briLocksOnce, init_bri_locks_cb, NULL, NULL);
}

typedef struct {
    wchar_t instance_name[256];
    wchar_t friendly_name[128];
} WmiIdEntry;

static void sanitize_id_w(const wchar_t *in, char *out, size_t max_len) {
    size_t j = 0;
    for (size_t i = 0; in && in[i] && j + 1 < max_len; i++) {
        if (iswalnum(in[i]) || in[i] == L'_') {
            out[j++] = (char)in[i];
        }
    }
    out[j] = '\0';
}

static void extract_edid_model_w(const wchar_t *id, char *out, size_t max_len) {
    out[0] = '\0';
    if (!id || !*id) return;
    const wchar_t *p = id;
    if (wcsncmp(p, L"\\\\?\\", 4) == 0 || wcsncmp(p, L"\\\\.\\", 4) == 0) p += 4;
    while (*p == L'\\' || *p == L'#' || *p == L'/') p++;
    const wchar_t *next_sep = p;
    while (*next_sep && *next_sep != L'\\' && *next_sep != L'#' && *next_sep != L'/') next_sep++;
    if (*next_sep) {
        p = next_sep + 1;
        while (*p == L'\\' || *p == L'#' || *p == L'/') p++;
        size_t len = 0;
        while (p[len] && p[len] != L'\\' && p[len] != L'#' && p[len] != L'/' && len + 1 < max_len) {
            out[len] = (char)p[len];
            len++;
        }
        out[len] = '\0';
    }
}

typedef struct {
    wchar_t gdi_device[64];      /* e.g. \\.\DISPLAY1 */
    wchar_t friendly_name[128];  /* EDID user-friendly name from CCD */
    wchar_t device_path[256];    /* \\?\DISPLAY#... */
    char edid_model[32];         /* e.g. DELA105 */
    char edid_serial[32];        /* Sanitized EDID ASCII or 32-bit hex serial */
    bool is_internal;
    bool consumed;
} CcdTargetInfo;

static bool ccd_tech_is_internal(DISPLAYCONFIG_VIDEO_OUTPUT_TECHNOLOGY tech) {
    return tech == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INTERNAL ||
           tech == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_LVDS ||
           tech == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DISPLAYPORT_EMBEDDED ||
           tech == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_UDI_EMBEDDED;
}

static const wchar_t *find_substr_ci_bri(const wchar_t *haystack, const wchar_t *needle) {
    if (!haystack || !needle || !*needle) return NULL;
    size_t nlen = wcslen(needle);
    for (const wchar_t *p = haystack; *p; p++) {
        if (_wcsnicmp(p, needle, nlen) == 0) return p;
    }
    return NULL;
}

#define MON_SERIAL_ID_PREFIX "MON_DISPLAY"
enum { MON_EDID_MODEL_LEN = 7 };

static bool is_valid_edid_model_code(const char *model) {
    if (!model) return false;
    for (int i = 0; i < MON_EDID_MODEL_LEN; i++) {
        if (!isalnum((unsigned char)model[i])) return false;
    }
    return model[MON_EDID_MODEL_LEN] == '\0';
}

static bool is_valid_serial_code(const char *serial) {
    if (!serial || !*serial) return false;
    for (const char *p = serial; *p; p++) {
        if (!isalnum((unsigned char)*p)) return false;
    }
    return true;
}

/* Single owner of the serial-pinned id format: MON_DISPLAY<EDID7>_S<SERIAL>. */
bool brightness_format_serial_monitor_id(const char *edid_model, const char *edid_serial,
                                         char *out_id, size_t out_max) {
    if (out_id && out_max > 0) out_id[0] = '\0';
    if (!out_id || out_max == 0) return false;
    if (!is_valid_edid_model_code(edid_model) || !is_valid_serial_code(edid_serial)) return false;
    int n = snprintf(out_id, out_max, "%s%s_S%s", MON_SERIAL_ID_PREFIX, edid_model, edid_serial);
    if (n < 0 || (size_t)n >= out_max) {
        out_id[0] = '\0';
        return false;
    }
    return true;
}

bool brightness_parse_edid_serial(const BYTE *edid, DWORD edid_size, char *out_serial, size_t max_len) {
    if (out_serial && max_len > 0) out_serial[0] = '\0';
    if (!edid || !out_serial || max_len == 0 || edid_size < 128) return false;

    /* 1. Prefer 18-byte descriptor tag 0xFF (Display Product Serial Number) */
    for (int off = 54; off <= 108; off += 18) {
        if (edid[off] == 0 && edid[off + 1] == 0 && edid[off + 2] == 0 && edid[off + 3] == 0xFF) {
            size_t j = 0;
            for (int k = 5; k < 18 && j + 1 < max_len; k++) {
                unsigned char ch = edid[off + k];
                if (ch == 0x0A || ch == 0x00) break;
                if (ch >= 0x20 && ch <= 0x7E && isalnum(ch)) {
                    out_serial[j++] = (char)toupper(ch);
                }
            }
            out_serial[j] = '\0';
            if (j >= 2) return true;
            out_serial[0] = '\0';
        }
    }

    /* 2. Fall back to 32-bit binary serial number (bytes 12..15, little-endian) */
    DWORD sn = (DWORD)edid[12] | ((DWORD)edid[13] << 8) | ((DWORD)edid[14] << 16) | ((DWORD)edid[15] << 24);
    if (sn != 0 && sn != 0x01010101UL) {
        snprintf(out_serial, max_len, "%08lX", (unsigned long)sn);
        return true;
    }
    return false;
}

static void read_edid_serial_from_device_path(const wchar_t *device_path, char *out_serial, size_t max_len) {
    if (!out_serial || max_len == 0) return;
    out_serial[0] = '\0';
    if (!device_path || !*device_path) return;

    const wchar_t *p = find_substr_ci_bri(device_path, L"DISPLAY#");
    if (!p) return;
    p += 8;

    const wchar_t *sep1 = wcschr(p, L'#');
    if (!sep1 || sep1 == p) return;
    const wchar_t *inst = sep1 + 1;
    const wchar_t *sep2 = wcschr(inst, L'#');
    int inst_len = sep2 ? (int)(sep2 - inst) : (int)wcslen(inst);
    if (inst_len <= 0) return;

    wchar_t reg_path[512];
    if (_snwprintf(reg_path, 512,
                   L"SYSTEM\\CurrentControlSet\\Enum\\DISPLAY\\%.*ls\\%.*ls\\Device Parameters",
                   (int)(sep1 - p), p, inst_len, inst) <= 0) {
        return;
    }
    reg_path[511] = L'\0';

    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, reg_path, 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return;
    }

    BYTE edid[256];
    DWORD edid_size = sizeof(edid);
    DWORD reg_type = 0;
    LONG rc = RegQueryValueExW(hKey, L"EDID", NULL, &reg_type, edid, &edid_size);
    RegCloseKey(hKey);
    if ((rc != ERROR_SUCCESS && rc != ERROR_MORE_DATA) || reg_type != REG_BINARY || edid_size < 128) {
        return;
    }

    brightness_parse_edid_serial(edid, edid_size, out_serial, max_len);
}

static int query_ccd_active_targets(CcdTargetInfo *out, int max_count) {
    if (!out || max_count <= 0) return 0;

    UINT32 path_count = 0, mode_count = 0;
    DISPLAYCONFIG_PATH_INFO *paths = NULL;
    DISPLAYCONFIG_MODE_INFO *modes = NULL;
    LONG err = ERROR_SUCCESS;

    for (int attempt = 0; attempt < 3; attempt++) {
        err = GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &path_count, &mode_count);
        if (err != ERROR_SUCCESS || path_count == 0) return 0;

        paths = (DISPLAYCONFIG_PATH_INFO *)calloc(path_count, sizeof(DISPLAYCONFIG_PATH_INFO));
        modes = (DISPLAYCONFIG_MODE_INFO *)calloc(mode_count ? mode_count : 1, sizeof(DISPLAYCONFIG_MODE_INFO));
        if (!paths || !modes) {
            free(paths);
            free(modes);
            return 0;
        }

        err = QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &path_count, paths, &mode_count, modes, NULL);
        if (err == ERROR_SUCCESS) break;

        free(paths); paths = NULL;
        free(modes); modes = NULL;
        if (err != ERROR_INSUFFICIENT_BUFFER) return 0;
    }

    if (err != ERROR_SUCCESS || !paths) {
        free(paths);
        free(modes);
        return 0;
    }

    int count = 0;
    for (UINT32 i = 0; i < path_count && count < max_count; i++) {
        if ((paths[i].flags & DISPLAYCONFIG_PATH_ACTIVE) == 0) continue;

        DISPLAYCONFIG_SOURCE_DEVICE_NAME src_name;
        memset(&src_name, 0, sizeof(src_name));
        src_name.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
        src_name.header.size = sizeof(src_name);
        src_name.header.adapterId = paths[i].sourceInfo.adapterId;
        src_name.header.id = paths[i].sourceInfo.id;
        if (DisplayConfigGetDeviceInfo(&src_name.header) != ERROR_SUCCESS) continue;

        DISPLAYCONFIG_TARGET_DEVICE_NAME tgt_name;
        memset(&tgt_name, 0, sizeof(tgt_name));
        tgt_name.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
        tgt_name.header.size = sizeof(tgt_name);
        tgt_name.header.adapterId = paths[i].targetInfo.adapterId;
        tgt_name.header.id = paths[i].targetInfo.id;
        if (DisplayConfigGetDeviceInfo(&tgt_name.header) != ERROR_SUCCESS) continue;

        /* Skip duplicate path entries for the same device path on the same GDI source */
        bool dup = false;
        for (int k = 0; k < count; k++) {
            if (_wcsicmp(out[k].gdi_device, src_name.viewGdiDeviceName) == 0 &&
                tgt_name.monitorDevicePath[0] &&
                _wcsicmp(out[k].device_path, tgt_name.monitorDevicePath) == 0) {
                dup = true;
                break;
            }
        }
        if (dup) continue;

        CcdTargetInfo *ci = &out[count++];
        memset(ci, 0, sizeof(*ci));
        wcsncpy(ci->gdi_device, src_name.viewGdiDeviceName, 63);
        wcsncpy(ci->friendly_name, tgt_name.monitorFriendlyDeviceName, 127);
        wcsncpy(ci->device_path, tgt_name.monitorDevicePath, 255);
        ci->is_internal = ccd_tech_is_internal(tgt_name.outputTechnology) ||
                          ccd_tech_is_internal(paths[i].targetInfo.outputTechnology);
        extract_edid_model_w(ci->device_path, ci->edid_model, sizeof(ci->edid_model));
        read_edid_serial_from_device_path(ci->device_path, ci->edid_serial, sizeof(ci->edid_serial));
    }

    free(paths);
    free(modes);
    return count;
}

static CcdTargetInfo *match_ccd_target(CcdTargetInfo *targets, int count,
                                       const wchar_t *gdi_device, const wchar_t *dd_device_id) {
    if (!targets || count <= 0 || !gdi_device || !gdi_device[0]) return NULL;

    char dd_edid[32] = "";
    if (dd_device_id && dd_device_id[0]) {
        extract_edid_model_w(dd_device_id, dd_edid, sizeof(dd_edid));
    }

    /* 1. Exact GDI device + EDID model match (handles cloned displays cleanly) */
    if (dd_edid[0]) {
        for (int i = 0; i < count; i++) {
            if (!targets[i].consumed &&
                _wcsicmp(targets[i].gdi_device, gdi_device) == 0 &&
                targets[i].edid_model[0] &&
                _stricmp(targets[i].edid_model, dd_edid) == 0) {
                targets[i].consumed = true;
                return &targets[i];
            }
        }
    }

    /* 2. First unconsumed CCD target on this GDI device */
    for (int i = 0; i < count; i++) {
        if (!targets[i].consumed && _wcsicmp(targets[i].gdi_device, gdi_device) == 0) {
            targets[i].consumed = true;
            return &targets[i];
        }
    }
    return NULL;
}

typedef struct {
    char edid[32];
    wchar_t device[64];
} ActiveEdidMap;

static void extract_edid_model_a(const char *id, char *out, size_t max_len) {
    out[0] = '\0';
    if (!id || !*id) return;
    const char *p = id;
    if (_strnicmp(p, "\\\\?\\", 4) == 0 || _strnicmp(p, "\\\\.\\", 4) == 0) p += 4;
    while (*p == '\\' || *p == '#' || *p == '/') p++;
    const char *next_sep = p;
    while (*next_sep && *next_sep != '\\' && *next_sep != '#' && *next_sep != '/') next_sep++;
    if (*next_sep) {
        p = next_sep + 1;
        while (*p == '\\' || *p == '#' || *p == '/') p++;
        size_t len = 0;
        while (p[len] && p[len] != '\\' && p[len] != '#' && p[len] != '/' && len + 1 < max_len) {
            out[len] = p[len];
            len++;
        }
        out[len] = '\0';
    }
}

static int get_active_desktop_map(ActiveEdidMap *out_map, int max_edids) {
    int count = 0;
    const DWORD ATTACHED_FLAG = 0x00000001;
    const DWORD ACTIVE_FLAG = 0x00000001;

    DISPLAY_DEVICEW adapter;
    memset(&adapter, 0, sizeof(adapter));
    adapter.cb = sizeof(adapter);

    for (DWORD i = 0; EnumDisplayDevicesW(NULL, i, &adapter, 0); i++) {
        if ((adapter.StateFlags & ATTACHED_FLAG) == 0) continue;

        DISPLAY_DEVICEW mon;
        memset(&mon, 0, sizeof(mon));
        mon.cb = sizeof(mon);

        for (DWORD j = 0; EnumDisplayDevicesW(adapter.DeviceName, j, &mon, 0); j++) {
            if ((mon.StateFlags & ACTIVE_FLAG) != 0 && mon.DeviceID[0] != L'\0') {
                char edid[32];
                extract_edid_model_w(mon.DeviceID, edid, sizeof(edid));
                if (edid[0] != '\0' && count < max_edids) {
                    bool already = false;
                    for (int k = 0; k < count; k++) {
                        if (_stricmp(out_map[k].edid, edid) == 0 &&
                            _wcsicmp(out_map[k].device, adapter.DeviceName) == 0) {
                            already = true;
                            break;
                        }
                    }
                    if (!already) {
                        settings_copy_str(out_map[count].edid, sizeof(out_map[count].edid), edid);
                        wcsncpy(out_map[count].device, adapter.DeviceName, 63);
                        out_map[count].device[63] = L'\0';
                        count++;
                    }
                }
            }
        }
    }
    return count;
}

static const wchar_t *match_wmi_friendly_by_edid_or_instance(const WmiIdEntry *entries, int count,
                                                              const wchar_t *instance_or_devid) {
    if (!entries || count <= 0 || !instance_or_devid || !*instance_or_devid) return NULL;
    char edid[32];
    extract_edid_model_w(instance_or_devid, edid, sizeof(edid));
    if (!edid[0]) return NULL;

    for (int i = 0; i < count; i++) {
        char entry_edid[32];
        extract_edid_model_w(entries[i].instance_name, entry_edid, sizeof(entry_edid));
        if (entry_edid[0] && _stricmp(entry_edid, edid) == 0) {
            return entries[i].friendly_name;
        }
    }
    return NULL;
}

static void query_wmi_session(MonitorInfo *out_mons, int *io_count,
                              WmiIdEntry *out_names, int *io_names_count, int max_names,
                              const CcdTargetInfo *ccd_targets, int ccd_count,
                              const ActiveEdidMap *active_map, int active_map_count) {
    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    bool need_uninit = (hr == S_OK || hr == S_FALSE);
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) {
        return;
    }

    IWbemLocator *pLoc = NULL;
    hr = CoCreateInstance(&CLSID_WbemLocator, 0, CLSCTX_INPROC_SERVER, &IID_IWbemLocator, (LPVOID *)&pLoc);
    if (!SUCCEEDED(hr) || !pLoc) {
        if (need_uninit) CoUninitialize();
        return;
    }

    BSTR bstrNamespace = SysAllocString(L"ROOT\\WMI");
    IWbemServices *pSvc = NULL;
    hr = IWbemLocator_ConnectServer(pLoc, bstrNamespace, NULL, NULL, 0, 0, 0, 0, &pSvc);
    SysFreeString(bstrNamespace);

    if (SUCCEEDED(hr) && pSvc) {
        CoSetProxyBlanket((IUnknown *)pSvc, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, NULL,
                          RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, NULL, EOAC_NONE);

        BSTR bstrWQL = SysAllocString(L"WQL");

        /* 1. Query WmiMonitorID on the same WMI connection as a fallback for friendly names */
        if (out_names && io_names_count && max_names > 0) {
            BSTR bstrIdQ = SysAllocString(L"SELECT InstanceName, UserFriendlyName FROM WmiMonitorID");
            IEnumWbemClassObject *pEnumId = NULL;
            if (SUCCEEDED(IWbemServices_ExecQuery(pSvc, bstrWQL, bstrIdQ,
                    WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, NULL, &pEnumId)) && pEnumId) {
                IWbemClassObject *pObj = NULL;
                ULONG uRet = 0;
                while (*io_names_count < max_names &&
                       IEnumWbemClassObject_Next(pEnumId, WBEM_INFINITE, 1, &pObj, &uRet) == S_OK && uRet == 1) {
                    VARIANT vtInst, vtName;
                    VariantInit(&vtInst);
                    VariantInit(&vtName);
                    IWbemClassObject_Get(pObj, L"InstanceName", 0, &vtInst, 0, 0);
                    IWbemClassObject_Get(pObj, L"UserFriendlyName", 0, &vtName, 0, 0);

                    if ((vtName.vt & VT_ARRAY) && vtName.parray) {
                        LONG lb = 0, ub = -1;
                        SafeArrayGetLBound(vtName.parray, 1, &lb);
                        SafeArrayGetUBound(vtName.parray, 1, &ub);
                        VARTYPE vtElem = vtName.vt & VT_TYPEMASK;
                        void *pData = NULL;
                        if (ub >= lb && SUCCEEDED(SafeArrayAccessData(vtName.parray, &pData)) && pData) {
                            wchar_t decoded[128];
                            LONG idx = 0;
                            LONG len = ub - lb + 1;
                            if (len > 127) len = 127;
                            for (LONG k = 0; k < len; k++) {
                                wchar_t ch = 0;
                                if (vtElem == VT_I4 || vtElem == VT_UI4) ch = (wchar_t)(((const LONG *)pData)[k]);
                                else if (vtElem == VT_I2 || vtElem == VT_UI2) ch = (wchar_t)(((const SHORT *)pData)[k]);
                                else if (vtElem == VT_UI1 || vtElem == VT_I1) ch = (wchar_t)(((const BYTE *)pData)[k]);
                                if (ch == 0) break;
                                decoded[idx++] = ch;
                            }
                            decoded[idx] = L'\0';
                            SafeArrayUnaccessData(vtName.parray);
                            while (idx > 0 && decoded[idx - 1] == L' ') decoded[--idx] = L'\0';

                            if (decoded[0] != L'\0') {
                                memset(&out_names[*io_names_count], 0, sizeof(WmiIdEntry));
                                if (vtInst.vt == VT_BSTR && vtInst.bstrVal) {
                                    wcsncpy(out_names[*io_names_count].instance_name, vtInst.bstrVal, 255);
                                }
                                wcsncpy(out_names[*io_names_count].friendly_name, decoded, 127);
                                (*io_names_count)++;
                            }
                        }
                    }
                    VariantClear(&vtInst);
                    VariantClear(&vtName);
                    IWbemClassObject_Release(pObj);
                }
                IEnumWbemClassObject_Release(pEnumId);
            }
            SysFreeString(bstrIdQ);
        }

        /* 2. Query WmiMonitorBrightness for internal panels */
        BSTR bstrBriQ = SysAllocString(L"SELECT InstanceName, CurrentBrightness FROM WmiMonitorBrightness");
        IEnumWbemClassObject *pEnumBri = NULL;
        if (SUCCEEDED(IWbemServices_ExecQuery(pSvc, bstrWQL, bstrBriQ,
                WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, NULL, &pEnumBri)) && pEnumBri) {
            IWbemClassObject *pObj = NULL;
            ULONG uRet = 0;
            while (IEnumWbemClassObject_Next(pEnumBri, WBEM_INFINITE, 1, &pObj, &uRet) == S_OK && uRet == 1) {
                if (*io_count >= MAX_APP_MONITORS) {
                    IWbemClassObject_Release(pObj);
                    break;
                }

                VARIANT vtInst, vtCur;
                VariantInit(&vtInst);
                VariantInit(&vtCur);
                IWbemClassObject_Get(pObj, L"InstanceName", 0, &vtInst, 0, 0);
                IWbemClassObject_Get(pObj, L"CurrentBrightness", 0, &vtCur, 0, 0);

                wchar_t inst[256] = L"InternalDisplay";
                if (vtInst.vt == VT_BSTR && vtInst.bstrVal) {
                    wcsncpy(inst, vtInst.bstrVal, 255);
                    inst[255] = L'\0';
                }

                char edid[32];
                extract_edid_model_w(inst, edid, sizeof(edid));

                bool attached = true;
                const wchar_t *mapped_dev = NULL;
                const wchar_t *ccd_friendly = NULL;

                /* Prefer CCD active targets for clamshell detection */
                if (ccd_count > 0) {
                    attached = false;
                    int internal_idx = -1;
                    int internal_total = 0;
                    for (int k = 0; k < ccd_count; k++) {
                        if (ccd_targets[k].is_internal) {
                            internal_idx = k;
                            internal_total++;
                        }
                        if (edid[0] && ccd_targets[k].edid_model[0] &&
                            _stricmp(ccd_targets[k].edid_model, edid) == 0) {
                            attached = true;
                            mapped_dev = ccd_targets[k].gdi_device;
                            if (ccd_targets[k].friendly_name[0]) ccd_friendly = ccd_targets[k].friendly_name;
                            break;
                        }
                    }
                    /* Handle drivers that report a generic EDID on the active eDP/LVDS panel */
                    if (!attached && internal_total == 1 && internal_idx >= 0) {
                        attached = true;
                        mapped_dev = ccd_targets[internal_idx].gdi_device;
                        if (ccd_targets[internal_idx].friendly_name[0]) {
                            ccd_friendly = ccd_targets[internal_idx].friendly_name;
                        }
                    }
                } else if (active_map_count > 0 && edid[0] != '\0') {
                    attached = false;
                    for (int k = 0; k < active_map_count; k++) {
                        if (_stricmp(active_map[k].edid, edid) == 0) {
                            attached = true;
                            mapped_dev = active_map[k].device;
                            break;
                        }
                    }
                }

                if (attached) {
                    MonitorInfo *m = &out_mons[*io_count];
                    memset(m, 0, sizeof(MonitorInfo));
                    m->is_internal = true;
                    m->supports_brightness = true;
                    wcsncpy(m->wmi_instance_name, inst, 255);
                    wcsncpy(m->device_name, inst, 255);
                    if (mapped_dev && *mapped_dev) {
                        wcsncpy(m->desktop_device, mapped_dev, 63);
                    }

                    char san[120];
                    sanitize_id_w(inst, san, sizeof(san));
                    snprintf(m->hardware_id, sizeof(m->hardware_id), "WMI_%s", san);
                    settings_copy_str(m->legacy_id, sizeof(m->legacy_id), m->hardware_id);

                    const wchar_t *wmi_friendly = (out_names && io_names_count)
                        ? match_wmi_friendly_by_edid_or_instance(out_names, *io_names_count, inst) : NULL;
                    if (ccd_friendly && *ccd_friendly) {
                        wcsncpy(m->model_name, ccd_friendly, 127);
                    } else if (wmi_friendly && *wmi_friendly) {
                        wcsncpy(m->model_name, wmi_friendly, 127);
                    } else {
                        wcsncpy(m->model_name, L"Built-in Display", 127);
                    }
                    wcsncpy(m->display_name, m->model_name, 127);

                    int cur = 50;
                    if (vtCur.vt == VT_UI1) cur = vtCur.bVal;
                    else if (vtCur.vt == VT_I4) cur = vtCur.lVal;
                    if (cur < 0) cur = 0;
                    if (cur > 100) cur = 100;
                    m->current_brightness = cur;
                    m->current_contrast = -1;
                    m->current_volume = -1;
                    m->min_brightness = 0;
                    m->max_brightness = 100;
                    m->clamp_min = 0;
                    m->clamp_max = 100;
                    (*io_count)++;
                }

                VariantClear(&vtInst);
                VariantClear(&vtCur);
                IWbemClassObject_Release(pObj);
            }
            IEnumWbemClassObject_Release(pEnumBri);
        }
        SysFreeString(bstrBriQ);
        SysFreeString(bstrWQL);
        IWbemServices_Release(pSvc);
    }

    IWbemLocator_Release(pLoc);
    if (need_uninit) CoUninitialize();
}

typedef struct {
    MonitorInfo *out_mons;
    int *io_count;
    const WmiIdEntry *wmi_names;
    int wmi_names_count;
    CcdTargetInfo *ccd_targets;
    int ccd_count;
    bool had_probe_failure;
} DetectEnumCtx;

static bool get_nth_active_monitor_device(const wchar_t *adapter_name, DWORD target_idx, DISPLAY_DEVICEW *out_dd) {
    if (!adapter_name || !adapter_name[0] || !out_dd) return false;
    DISPLAY_DEVICEW tmp;
    DWORD active_seen = 0;
    for (DWORD j = 0; ; j++) {
        memset(&tmp, 0, sizeof(tmp));
        tmp.cb = sizeof(tmp);
        if (!EnumDisplayDevicesW(adapter_name, j, &tmp, 0)) break;
        if (tmp.StateFlags & 0x00000001 /* DISPLAY_DEVICE_ACTIVE */) {
            if (active_seen == target_idx) {
                *out_dd = tmp;
                return true;
            }
            active_seen++;
        }
    }
    memset(out_dd, 0, sizeof(*out_dd));
    return false;
}

static bool ddc_get_vcp_with_retry(HANDLE hPhys, BYTE vcp_code, DWORD *out_cur, DWORD *out_max) {
    MC_VCP_CODE_TYPE pvct;
    for (int attempt = 0; attempt < 2; attempt++) {
        if (attempt > 0) Sleep(40);
        DWORD cur = 0, max_v = 0;
        if (GetVCPFeatureAndVCPFeatureReply(hPhys, vcp_code, &pvct, &cur, &max_v) && max_v > 0) {
            if (out_cur) *out_cur = cur;
            if (out_max) *out_max = max_v;
            return true;
        }
    }
    return false;
}

static bool dedup_internal_panel(DetectEnumCtx *ctx, const wchar_t *stable_id,
                                 const CcdTargetInfo *ccd, const wchar_t *model_str,
                                 const wchar_t *desktop_dev, bool is_primary) {
    char edid[32] = "";
    if (ccd && ccd->edid_model[0]) {
        settings_copy_str(edid, sizeof(edid), ccd->edid_model);
    } else {
        extract_edid_model_w(stable_id, edid, sizeof(edid));
    }

    for (int k = 0; k < *ctx->io_count; k++) {
        if (!ctx->out_mons[k].is_internal) continue;

        bool matched = false;
        if (desktop_dev && desktop_dev[0] && ctx->out_mons[k].desktop_device[0] &&
            _wcsicmp(ctx->out_mons[k].desktop_device, desktop_dev) == 0) {
            matched = true;
        }
        if (!matched && edid[0]) {
            char k_edid[32];
            extract_edid_model_w(ctx->out_mons[k].wmi_instance_name, k_edid, sizeof(k_edid));
            if (k_edid[0] && _stricmp(k_edid, edid) == 0) {
                matched = true;
            }
        }
        if (!matched && ccd && ccd->is_internal && *ctx->io_count == 1) {
            matched = true;
        }

        if (matched) {
            if (is_primary) ctx->out_mons[k].is_primary = true;
            if (!ctx->out_mons[k].desktop_device[0] && desktop_dev && desktop_dev[0]) {
                wcsncpy(ctx->out_mons[k].desktop_device, desktop_dev, 63);
            }
            const wchar_t *better_name = (ccd && ccd->friendly_name[0]) ? ccd->friendly_name : model_str;
            if (wcscmp(ctx->out_mons[k].model_name, L"Built-in Display") == 0 &&
                better_name && better_name[0] && wcsstr(better_name, L"Generic") == NULL) {
                wcsncpy(ctx->out_mons[k].model_name, better_name, 127);
                wcsncpy(ctx->out_mons[k].display_name, better_name, 127);
            }
            return true;
        }
    }
    return false;
}

static void init_external_monitor_entry(MonitorInfo *m, const DetectEnumCtx *ctx,
                                        const wchar_t *desktop_dev, const wchar_t *stable_id,
                                        const CcdTargetInfo *ccd, const wchar_t *model_str,
                                        const wchar_t *phys_desc, DWORD phys_idx,
                                        HANDLE phys_handle, bool has_phys_handle,
                                        bool supports_bri, bool is_primary) {
    memset(m, 0, sizeof(MonitorInfo));
    m->is_internal = false;
    m->is_primary = is_primary;
    m->supports_brightness = supports_bri;
    m->has_physical_handle = has_phys_handle;
    m->physical_handle = phys_handle;
    m->physical_index = (int)phys_idx;
    if (desktop_dev && desktop_dev[0]) {
        wcsncpy(m->device_name, desktop_dev, 255);
        wcsncpy(m->desktop_device, desktop_dev, 63);
    }

    const wchar_t *id_source = (ccd && ccd->device_path[0]) ? ccd->device_path : stable_id;
    char san_stable[120];
    sanitize_id_w(id_source, san_stable, sizeof(san_stable));
    char san_dev[64];
    sanitize_id_w(desktop_dev ? desktop_dev : L"", san_dev, sizeof(san_dev));

    /* Serial-pinned ID keeps identical dual monitors distinct across docks/ports
       while preserving the MON_DISPLAY<EDID7> prefix for extract_mon_edid_model().
       Malformed model codes fall back to the stable device-path id. */
    bool serial_id_ok = ccd && brightness_format_serial_monitor_id(
        ccd->edid_model, ccd->edid_serial, m->hardware_id, sizeof(m->hardware_id));
    if (!serial_id_ok) {
        if (san_stable[0]) {
            snprintf(m->hardware_id, sizeof(m->hardware_id), "MON_%s", san_stable);
        } else {
            snprintf(m->hardware_id, sizeof(m->hardware_id), "PHY_%s_%lu", san_dev, phys_idx);
        }
    }
    snprintf(m->legacy_id, sizeof(m->legacy_id), "PHY_%s_%lu", san_dev, phys_idx);

    const wchar_t *wmi_friendly = match_wmi_friendly_by_edid_or_instance(
        ctx->wmi_names, ctx->wmi_names_count, id_source);

    if (ccd && ccd->friendly_name[0] && wcsstr(ccd->friendly_name, L"Generic") == NULL) {
        wcsncpy(m->model_name, ccd->friendly_name, 127);
    } else if (wmi_friendly && *wmi_friendly) {
        wcsncpy(m->model_name, wmi_friendly, 127);
    } else if (phys_desc && phys_desc[0] && wcsstr(phys_desc, L"Generic") == NULL) {
        wcsncpy(m->model_name, phys_desc, 127);
    } else if (model_str && model_str[0] && wcsstr(model_str, L"Generic") == NULL) {
        wcsncpy(m->model_name, model_str, 127);
    } else {
        swprintf(m->model_name, 128, L"External Monitor %d", *ctx->io_count + 1);
    }
    wcsncpy(m->display_name, m->model_name, 127);
    m->current_brightness = 50;
    m->current_contrast = -1;
    m->current_volume = -1;
    m->min_brightness = 0;
    m->max_brightness = 100;
    m->clamp_min = 0;
    m->clamp_max = 100;
}

static BOOL CALLBACK EnumMonitorsProc(HMONITOR hMon, HDC hdc, LPRECT lpRect, LPARAM lParam) {
    (void)hdc; (void)lpRect;
    DetectEnumCtx *ctx = (DetectEnumCtx *)lParam;
    if (*ctx->io_count >= MAX_APP_MONITORS) return FALSE;

    MONITORINFOEXW mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    bool is_primary = false;
    if (GetMonitorInfoW(hMon, (LPMONITORINFO)&mi)) {
        is_primary = ((mi.dwFlags & MONITORINFOF_PRIMARY) != 0);
    } else {
        mi.szDevice[0] = L'\0';
    }

    DWORD physCount = 0;
    PHYSICAL_MONITOR *pPhys = NULL;
    BOOL gotPhys = FALSE;
    if (GetNumberOfPhysicalMonitorsFromHMONITOR(hMon, &physCount) && physCount > 0) {
        pPhys = (PHYSICAL_MONITOR *)malloc(sizeof(PHYSICAL_MONITOR) * physCount);
        if (pPhys) {
            if (GetPhysicalMonitorsFromHMONITOR(hMon, physCount, pPhys)) {
                gotPhys = TRUE;
            } else {
                free(pPhys);
                pPhys = NULL;
            }
        }
    }

    if (!gotPhys) {
        DISPLAY_DEVICEW dd;
        wchar_t stable_id[256] = L"";
        wchar_t model_str[128] = L"";
        if (mi.szDevice[0] && get_nth_active_monitor_device(mi.szDevice, 0, &dd)) {
            wcsncpy(stable_id, dd.DeviceID, 255);
            wcsncpy(model_str, dd.DeviceString, 127);
        }
        CcdTargetInfo *ccd = match_ccd_target(ctx->ccd_targets, ctx->ccd_count, mi.szDevice, stable_id);
        if (!dedup_internal_panel(ctx, stable_id, ccd, model_str, mi.szDevice, is_primary) &&
            *ctx->io_count < MAX_APP_MONITORS) {
            ctx->had_probe_failure = true; /* Transient driver/dock state: ask main.c to retry */
            MonitorInfo *m = &ctx->out_mons[*ctx->io_count];
            init_external_monitor_entry(m, ctx, mi.szDevice, stable_id, ccd, model_str,
                                        NULL, 0, NULL, false, false, is_primary);
            (*ctx->io_count)++;
        }
        return TRUE;
    }

    for (DWORD i = 0; i < physCount; i++) {
        if (*ctx->io_count >= MAX_APP_MONITORS) {
            DestroyPhysicalMonitors(1, &pPhys[i]);
            continue;
        }

        DISPLAY_DEVICEW dd;
        wchar_t stable_id[256] = L"";
        wchar_t model_str[128] = L"";
        if (mi.szDevice[0] && get_nth_active_monitor_device(mi.szDevice, i, &dd)) {
            wcsncpy(stable_id, dd.DeviceID, 255);
            wcsncpy(model_str, dd.DeviceString, 127);
        }
        CcdTargetInfo *ccd = match_ccd_target(ctx->ccd_targets, ctx->ccd_count, mi.szDevice, stable_id);

        if (dedup_internal_panel(ctx, stable_id, ccd, model_str, mi.szDevice, is_primary)) {
            DestroyPhysicalMonitors(1, &pPhys[i]);
            continue;
        }

        if (g_allocatedPhysCount >= sizeof(g_allocatedPhys) / sizeof(g_allocatedPhys[0])) {
            DestroyPhysicalMonitors(1, &pPhys[i]);
            continue;
        }
        g_allocatedPhys[g_allocatedPhysCount++] = pPhys[i];

        MonitorInfo *m = &ctx->out_mons[*ctx->io_count];
        init_external_monitor_entry(m, ctx, mi.szDevice, stable_id, ccd, model_str,
                                    pPhys[i].szPhysicalMonitorDescription, i,
                                    pPhys[i].hPhysicalMonitor, true, false, is_primary);

        /* Probe brightness with retry; only advertise supports_brightness if the monitor answers */
        DWORD vcpCur = 0, vcpMax = 0;
        DWORD minB = 0, curB = 50, maxB = 100;
        if (ddc_get_vcp_with_retry(pPhys[i].hPhysicalMonitor, 0x10, &vcpCur, &vcpMax)) {
            m->current_brightness = ddc_scale_from_raw(vcpCur, vcpMax);
            m->min_brightness = 0;
            m->max_brightness = (int)vcpMax;
            m->use_high_level_bri = false;
            m->supports_brightness = true;
        } else {
            Sleep(35);
            if (GetMonitorBrightness(pPhys[i].hPhysicalMonitor, &minB, &curB, &maxB)) {
                DWORD adj = (curB > minB) ? (curB - minB) : 0;
                m->current_brightness = (maxB > minB)
                    ? ddc_scale_from_raw(adj, maxB - minB)
                    : ddc_scale_from_raw(curB, 100);
                m->min_brightness = (int)minB;
                m->max_brightness = (int)maxB;
                m->use_high_level_bri = true;
                m->supports_brightness = true;
            } else {
                m->supports_brightness = false;
                ctx->had_probe_failure = true;
            }
        }

        /* Pace subsequent VCP reads so monitor I2C scalers do not NACK rapid bursts */
        if (m->supports_brightness) {
            Sleep(35);
            if (ddc_get_vcp_with_retry(pPhys[i].hPhysicalMonitor, 0x12, &vcpCur, &vcpMax)) {
                m->current_contrast = ddc_scale_from_raw(vcpCur, vcpMax);
            }
            Sleep(35);
            if (ddc_get_vcp_with_retry(pPhys[i].hPhysicalMonitor, 0x62, &vcpCur, &vcpMax)) {
                m->current_volume = ddc_scale_from_raw(vcpCur, vcpMax);
            }
        }

        daemon_log("EnumMonitorsProc: slot=%d dev='%ls' id='%s' model='%ls' bri_ok=%d cur=%d",
                   *ctx->io_count, mi.szDevice, m->hardware_id, m->model_name,
                   m->supports_brightness, m->current_brightness);

        (*ctx->io_count)++;
    }

    free(pPhys);
    return TRUE;
}

static void cleanup_physical_monitors_locked(void) {
    if (g_allocatedPhysCount > 0) {
        DestroyPhysicalMonitors(g_allocatedPhysCount, g_allocatedPhys);
        g_allocatedPhysCount = 0;
    }
}

static bool is_placeholder_device_id(const char *id) {
    if (!id || !*id) return true;
    /* Case-insensitive check for Windows transient/fallback monitor IDs */
    for (const char *p = id; *p; p++) {
        if (_strnicmp(p, "Default_Monitor", 15) == 0 ||
            _strnicmp(p, "DefaultMonitor", 14) == 0) {
            return true;
        }
    }
    return false;
}

static bool is_stable_monitor_id(const char *id) {
    if (!id || !*id || is_placeholder_device_id(id)) return false;
    return (_strnicmp(id, "MON_", 4) == 0 || _strnicmp(id, "WMI_", 4) == 0);
}

/* MON_ ids are built from the Windows device path, e.g.
   MON_MONITOR<EDIDmodel><volatile instance> or MON_DISPLAY<EDIDmodel><volatile instance>.
   The instance suffix changes when a monitor is reconnected, but the 7-char EDID model
   code (3-letter vendor + 4-hex product) stays the same. Extract that model code. */
static void extract_mon_edid_model(const char *hw_id, char *out, size_t max_len) {
    if (!out || max_len == 0) return;
    out[0] = '\0';
    if (!hw_id || _strnicmp(hw_id, "MON_", 4) != 0) return;
    const char *p = hw_id + 4;
    if (_strnicmp(p, "MONITOR", 7) == 0) p += 7;
    else if (_strnicmp(p, "DISPLAY", 7) == 0) p += 7;
    else return;
    size_t n = 0;
    while (n < MON_EDID_MODEL_LEN && p[n] && n + 1 < max_len) {
        out[n] = p[n];
        n++;
    }
    out[n] = '\0';
}

/* Serial-pinned external ids look like MON_DISPLAY<EDID7>_S<SERIAL>.
   Extract the serial suffix so two identical monitors with different serials
   never match each other. */
static bool extract_mon_serial(const char *hw_id, char *out, size_t max_len) {
    if (out && max_len > 0) out[0] = '\0';
    if (!hw_id || !out || max_len == 0) return false;
    const size_t prefix_len = sizeof(MON_SERIAL_ID_PREFIX) - 1;
    if (_strnicmp(hw_id, MON_SERIAL_ID_PREFIX, prefix_len) != 0) return false;
    const char *rest = hw_id + prefix_len;
    for (int i = 0; i < MON_EDID_MODEL_LEN; i++) {
        if (!isalnum((unsigned char)rest[i])) return false; /* rejects a short model too */
    }
    const char *p = rest + MON_EDID_MODEL_LEN;
    if (p[0] != '_' || (p[1] != 'S' && p[1] != 's')) return false;
    const char *serial = p + 2;
    if (!*serial) return false;
    size_t j = 0;
    while (serial[j] && j + 1 < max_len) {
        out[j] = serial[j];
        j++;
    }
    out[j] = '\0';
    return j > 0;
}

static bool monitor_ids_conflict_by_serial(const char *id_a, const char *id_b) {
    char sa[40], sb[40];
    if (!extract_mon_serial(id_a, sa, sizeof(sa))) return false;
    if (!extract_mon_serial(id_b, sb, sizeof(sb))) return false;
    return _stricmp(sa, sb) != 0;
}

bool brightness_match_known_monitor(const char *km_hw_id, const char *km_legacy_id, bool km_internal,
                                    const char *m_hw_id, const char *m_legacy_id, bool m_internal) {
    if (!km_hw_id || !*km_hw_id || !m_hw_id || !*m_hw_id) return false;
    if (km_internal != m_internal) return false;
    if (_stricmp(km_hw_id, m_hw_id) == 0) return true;
    if (!m_legacy_id || !*m_legacy_id) return false;
    if (_stricmp(km_hw_id, m_legacy_id) == 0) return true;

    /* Same model but a different serial means a different physical monitor. */
    if (monitor_ids_conflict_by_serial(km_hw_id, m_hw_id)) return false;

    bool km_stable = is_stable_monitor_id(km_hw_id);
    bool m_stable = is_stable_monitor_id(m_hw_id);

    /* Port match is safe when either side has no distinct EDID-based id:
       - the live monitor has no DeviceID yet (transient reconnect state), or
       - the saved entry was recorded before stable ids existed. */
    if ((!km_stable || !m_stable) && km_legacy_id && *km_legacy_id &&
        _stricmp(km_legacy_id, m_legacy_id) == 0) {
        return true;
    }

    /* Both sides have stable MON_ ids. Windows changes the volatile device-path
       suffix on reconnect, so match by port AND EDID model code. A model-only
       match is handled by brightness_find_known_monitor_match() and only when
       there is exactly one unused candidate. */
    if (!km_internal && km_stable && m_stable && km_legacy_id && *km_legacy_id &&
        _stricmp(km_legacy_id, m_legacy_id) == 0 &&
        _strnicmp(km_hw_id, "MON_", 4) == 0 && _strnicmp(m_hw_id, "MON_", 4) == 0) {
        char km_model[16], m_model[16];
        extract_mon_edid_model(km_hw_id, km_model, sizeof(km_model));
        extract_mon_edid_model(m_hw_id, m_model, sizeof(m_model));
        if (km_model[0] && m_model[0] && _stricmp(km_model, m_model) == 0) {
            return true;
        }
    }
    return false;
}

int brightness_find_known_monitor_match(const KnownMonitorEntry *known, int known_count,
                                        const bool *used,
                                        const char *m_hw_id, const char *m_legacy_id, bool m_internal) {
    if (!known || known_count <= 0 || !m_hw_id || !*m_hw_id) return -1;

    /* 1. Exact hardware id. */
    for (int k = 0; k < known_count; k++) {
        if (used && used[k]) continue;
        if (known[k].is_internal == m_internal &&
            _stricmp(known[k].hardware_id, m_hw_id) == 0) {
            return k;
        }
    }

    /* 2. Strong match: legacy id, or same port plus same EDID model. */
    int other = -1;
    for (int k = 0; k < known_count; k++) {
        if (used && used[k]) continue;
        const KnownMonitorEntry *km = &known[k];
        if (!brightness_match_known_monitor(km->hardware_id, km->legacy_id, km->is_internal,
                                            m_hw_id, m_legacy_id, m_internal)) {
            continue;
        }
        if (km->legacy_id[0] && m_legacy_id && *m_legacy_id &&
            _stricmp(km->legacy_id, m_legacy_id) == 0) {
            return k;
        }
        if (other < 0) other = k;
    }
    if (other >= 0) return other;

    /* 3. Model-only fallback for a reconnected external MON_ monitor whose
       suffix and port both changed. Only safe when exactly one unused saved
       entry has that EDID model; two identical monitors stay unmatched. */
    if (!m_internal && is_stable_monitor_id(m_hw_id) && _strnicmp(m_hw_id, "MON_", 4) == 0) {
        char m_model[16];
        extract_mon_edid_model(m_hw_id, m_model, sizeof(m_model));
        if (!m_model[0]) return -1;

        int candidate = -1;
        int count = 0;
        for (int k = 0; k < known_count; k++) {
            if (used && used[k]) continue;
            const KnownMonitorEntry *km = &known[k];
            if (km->is_internal || !is_stable_monitor_id(km->hardware_id) ||
                _strnicmp(km->hardware_id, "MON_", 4) != 0) {
                continue;
            }
            if (monitor_ids_conflict_by_serial(km->hardware_id, m_hw_id)) continue;
            char km_model[16];
            extract_mon_edid_model(km->hardware_id, km_model, sizeof(km_model));
            if (km_model[0] && _stricmp(km_model, m_model) == 0) {
                candidate = k;
                count++;
                if (count > 1) return -1;
            }
        }
        if (count == 1) return candidate;
    }
    return -1;
}

/* Last-resort stale-id lookup: find the only live external monitor with the
   target's EDID model. Serial-pinned ids with a different serial never match. */
int brightness_find_live_monitor_by_model(const MonitorInfo *live, int live_count, const char *target_id) {
    if (!live || live_count <= 0 || !target_id || _strnicmp(target_id, "MON_", 4) != 0) return -1;
    char t_model[16];
    extract_mon_edid_model(target_id, t_model, sizeof(t_model));
    if (!t_model[0]) return -1;

    int candidate = -1;
    int count = 0;
    for (int m = 0; m < live_count; m++) {
        if (live[m].is_internal) continue;
        if (monitor_ids_conflict_by_serial(target_id, live[m].hardware_id)) continue;
        char lm[16];
        extract_mon_edid_model(live[m].hardware_id, lm, sizeof(lm));
        if (lm[0] && _stricmp(lm, t_model) == 0) {
            candidate = m;
            count++;
            if (count > 1) return -1;
        }
    }
    return count == 1 ? candidate : -1;
}

/* Map any saved or legacy monitor id to the live monitor id. This lets actions
   work before the reconnect sync rewrites saved references. */
bool brightness_resolve_monitor_id(const char *target_id, char *out_live_id, size_t out_max) {
    if (!target_id || !*target_id || !out_live_id || out_max == 0) return false;
    if (_stricmp(target_id, "ALL") == 0 || _stricmp(target_id, "PRIMARY") == 0) return false;
    out_live_id[0] = '\0';
    ensure_bri_locks();

    MonitorInfo live[MAX_APP_MONITORS];
    int live_count = 0;
    EnterCriticalSection(&g_cs);
    live_count = g_monitorCount;
    if (live_count > MAX_APP_MONITORS) live_count = MAX_APP_MONITORS;
    memcpy(live, g_monitors, sizeof(MonitorInfo) * (size_t)live_count);
    LeaveCriticalSection(&g_cs);

    /* 1. Exact match against a live monitor. */
    for (int m = 0; m < live_count; m++) {
        if (_stricmp(live[m].hardware_id, target_id) == 0 ||
            (live[m].legacy_id[0] && _stricmp(live[m].legacy_id, target_id) == 0)) {
            settings_copy_str(out_live_id, out_max, live[m].hardware_id);
            return true;
        }
    }

    /* 2. Match the target to a saved entry, then follow the reconnect match to
       the live monitor that entry now represents. */
    KnownMonitorEntry known[MAX_KNOWN_MONITORS];
    int known_count = 0;
    if (g_settings && live_count > 0) {
        settings_lock();
        known_count = g_settings->known_monitor_count;
        if (known_count > MAX_KNOWN_MONITORS) known_count = MAX_KNOWN_MONITORS;
        if (known_count > 0) {
            memcpy(known, g_settings->known_monitors,
                   sizeof(KnownMonitorEntry) * (size_t)known_count);
        }
        settings_unlock();
    }
    bool used[MAX_KNOWN_MONITORS];
    memset(used, 0, sizeof(used));
    for (int m = 0; m < live_count; m++) {
        int match = brightness_find_known_monitor_match(
            known, known_count, used, live[m].hardware_id, live[m].legacy_id, live[m].is_internal);
        if (match < 0) continue;
        used[match] = true;
        if (_stricmp(known[match].hardware_id, target_id) == 0 ||
            (known[match].legacy_id[0] && _stricmp(known[match].legacy_id, target_id) == 0)) {
            settings_copy_str(out_live_id, out_max, live[m].hardware_id);
            return true;
        }
    }

    /* 3. Last resort for a stale MON_ id that no longer exists in settings:
       use the EDID model when exactly one live monitor has it. */
    if (live_count > 0) {
        int candidate = brightness_find_live_monitor_by_model(live, live_count, target_id);
        if (candidate >= 0) {
            settings_copy_str(out_live_id, out_max, live[candidate].hardware_id);
            return true;
        }
    }
    return false;
}

/* True when a saved target resolves on the current monitor list.
   PRIMARY, ALL, and empty targets always count as available. */
bool brightness_monitor_target_available(const char *target_id) {
    if (!target_id || !*target_id) return true;
    if (_stricmp(target_id, "PRIMARY") == 0 || _stricmp(target_id, "ALL") == 0) return true;
    char resolved[128];
    return brightness_resolve_monitor_id(target_id, resolved, sizeof(resolved));
}

static bool monitor_id_is_referenced(const AppSettings *settings, const char *id) {
    if (!settings || !id || !*id) return false;
    for (int s = 0; s < settings->shortcut_count; s++) {
        if (_stricmp(settings->shortcuts[s].target_monitor_id, id) == 0) return true;
    }
    for (int s = 0; s < settings->schedule_count; s++) {
        if (_stricmp(settings->schedules[s].target_monitor_id, id) == 0) return true;
    }
    for (int t = 0; t < settings->tray_icon_count; t++) {
        if (_stricmp(settings->tray_icons[t].target_monitor_id, id) == 0) return true;
    }
    return false;
}

/* Decide whether an offline saved monitor row is a transient ghost entry. */
bool brightness_should_prune_monitor(const KnownMonitorEntry *km, bool used, const AppSettings *settings) {
    if (!km || used) return false;
    if (is_stable_monitor_id(km->hardware_id)) return false;
    if (km->nickname[0] || km->custom_diagonal_inches > 0.0 ||
        km->clamp_min != 0 || km->clamp_max != 100) {
        return false;
    }
    return !monitor_id_is_referenced(settings, km->hardware_id);
}

static void sync_detected_monitors_with_settings(MonitorInfo *mons, int count) {
    if (!g_settings) return;

    char now_iso[64];
    settings_format_now_utc_iso(now_iso, sizeof(now_iso));
    bool shortcuts_changed = false;
    bool known_changed = false;

    settings_lock();

    bool known_used[MAX_KNOWN_MONITORS];
    memset(known_used, 0, sizeof(known_used));

    for (int i = 0; i < count; i++) {
        MonitorInfo *m = &mons[i];
        int match = brightness_find_known_monitor_match(
            g_settings->known_monitors, g_settings->known_monitor_count, known_used,
            m->hardware_id, m->legacy_id, m->is_internal);

        if (match >= 0) {
            known_used[match] = true;
            KnownMonitorEntry *km = &g_settings->known_monitors[match];

            /* Reconnected monitors get a new device-path id. Move every saved
               reference from the old id to the new one so hotkeys, tray icons and
               schedules keep targeting the same physical display. */
            if (!m->is_internal && strcmp(km->hardware_id, m->hardware_id) != 0 &&
                (is_stable_monitor_id(m->hardware_id) || !is_stable_monitor_id(km->hardware_id))) {
                for (int s = 0; s < g_settings->shortcut_count; s++) {
                    if (_stricmp(g_settings->shortcuts[s].target_monitor_id, km->hardware_id) == 0) {
                        settings_copy_str(g_settings->shortcuts[s].target_monitor_id,
                                          sizeof(g_settings->shortcuts[s].target_monitor_id),
                                          m->hardware_id);
                        shortcuts_changed = true;
                    }
                }
                for (int s = 0; s < g_settings->schedule_count; s++) {
                    if (_stricmp(g_settings->schedules[s].target_monitor_id, km->hardware_id) == 0) {
                        settings_copy_str(g_settings->schedules[s].target_monitor_id,
                                          sizeof(g_settings->schedules[s].target_monitor_id),
                                          m->hardware_id);
                        shortcuts_changed = true;
                    }
                }
                for (int t = 0; t < g_settings->tray_icon_count; t++) {
                    if (_stricmp(g_settings->tray_icons[t].target_monitor_id, km->hardware_id) == 0) {
                        settings_copy_str(g_settings->tray_icons[t].target_monitor_id,
                                          sizeof(g_settings->tray_icons[t].target_monitor_id),
                                          m->hardware_id);
                        shortcuts_changed = true;
                    }
                }
                daemon_log("brightness: monitor id updated '%s' -> '%s'",
                           km->hardware_id, m->hardware_id);
                settings_copy_str(km->hardware_id, sizeof(km->hardware_id), m->hardware_id);
                known_changed = true;
            }

            if (m->legacy_id[0] && strcmp(km->legacy_id, m->legacy_id) != 0) {
                settings_copy_str(km->legacy_id, sizeof(km->legacy_id), m->legacy_id);
                known_changed = true;
            }

            char dev_utf8[256];
            char model_utf8[128];
            wide_to_utf8(m->device_name, dev_utf8, sizeof(dev_utf8));
            wide_to_utf8(m->model_name, model_utf8, sizeof(model_utf8));

            if (strcmp(km->device_name, dev_utf8) != 0) {
                settings_copy_str(km->device_name, sizeof(km->device_name), dev_utf8);
                known_changed = true;
            }
            bool is_generic_name = (_strnicmp(model_utf8, "External Monitor", 16) == 0 ||
                                    _stricmp(model_utf8, "Built-in Display") == 0);
            bool saved_is_generic = (!km->system_model_name[0] ||
                                     _strnicmp(km->system_model_name, "External Monitor", 16) == 0 ||
                                     _stricmp(km->system_model_name, "Built-in Display") == 0);

            if (model_utf8[0] && (!is_generic_name || saved_is_generic) &&
                strcmp(km->system_model_name, model_utf8) != 0) {
                settings_copy_str(km->system_model_name, sizeof(km->system_model_name), model_utf8);
                known_changed = true;
            } else if (is_generic_name && !saved_is_generic && !km->nickname[0]) {
                /* Reuse the saved real model name while WMI/CCD is settling */
                utf8_to_wide(km->system_model_name, m->model_name, 128);
                utf8_to_wide(km->system_model_name, m->display_name, 128);
            }

            if (strcmp(km->last_seen, now_iso) != 0) {
                settings_copy_str(km->last_seen, sizeof(km->last_seen), now_iso);
            }

            if (km->nickname[0]) {
                utf8_to_wide(km->nickname, m->nickname, 64);
                utf8_to_wide(km->nickname, m->display_name, 128);
            }
            settings_copy_str(km->display_name, sizeof(km->display_name),
                              km->nickname[0] ? km->nickname : km->system_model_name);
            int cmin = km->clamp_min;
            int cmax = km->clamp_max;
            if (cmin < 0) cmin = 0;
            if (cmin > 100) cmin = 100;
            if (cmax < 0) cmax = 0;
            if (cmax > 100) cmax = 100;
            if (cmin > cmax) { int tmp = cmin; cmin = cmax; cmax = tmp; }
            m->clamp_min = cmin;
            m->clamp_max = cmax;
        } else if (is_stable_monitor_id(m->hardware_id) &&
                   g_settings->known_monitor_count < MAX_KNOWN_MONITORS) {
            KnownMonitorEntry *km = &g_settings->known_monitors[g_settings->known_monitor_count++];
            known_used[g_settings->known_monitor_count - 1] = true;
            memset(km, 0, sizeof(KnownMonitorEntry));
            settings_copy_str(km->hardware_id, sizeof(km->hardware_id), m->hardware_id);
            settings_copy_str(km->legacy_id, sizeof(km->legacy_id), m->legacy_id);
            wide_to_utf8(m->device_name, km->device_name, sizeof(km->device_name));
            wide_to_utf8(m->model_name, km->system_model_name, sizeof(km->system_model_name));
            km->is_internal = m->is_internal;
            km->clamp_min = 0;
            km->clamp_max = 100;
            m->clamp_min = 0;
            m->clamp_max = 100;
            settings_copy_str(km->first_seen, sizeof(km->first_seen), now_iso);
            settings_copy_str(km->last_seen, sizeof(km->last_seen), now_iso);
            settings_copy_str(km->display_name, sizeof(km->display_name), km->system_model_name);
            known_changed = true;
        }
    }

    /* Prune offline uncustomized placeholder entries left by transient display switches.
       Skip on an incomplete refresh so a probe failure or WMI timeout cannot drop a
       monitor that is actually connected. */
    if (!brightness_needs_retry()) {
        for (int k = g_settings->known_monitor_count - 1; k >= 0; k--) {
            if (!brightness_should_prune_monitor(&g_settings->known_monitors[k], known_used[k], g_settings)) {
                continue;
            }
            KnownMonitorEntry *km = &g_settings->known_monitors[k];
            daemon_log("brightness: pruning ghost monitor entry '%s' (%s)", km->hardware_id, km->system_model_name);
            for (int j = k; j + 1 < g_settings->known_monitor_count; j++) {
                g_settings->known_monitors[j] = g_settings->known_monitors[j + 1];
            }
            g_settings->known_monitor_count--;
            known_changed = true;
        }
    }

    bool should_save = (known_changed || shortcuts_changed);

    settings_unlock();

    if (should_save) {
        if (!settings_save_locked(g_settings)) {
            daemon_log("brightness: failed to save updated monitor ids");
        }
    }
}

typedef struct {
    MonitorInfo detected[MAX_APP_MONITORS];
    int detected_count;
    CcdTargetInfo ccd_targets[MAX_APP_MONITORS];
    int ccd_count;
    ActiveEdidMap active_edids[MAX_APP_MONITORS];
    int active_edids_count;
    WmiIdEntry wmi_names[MAX_APP_MONITORS];
    int wmi_names_count;
    volatile LONG ref_count;
} WmiDetectCtx;

static void wmi_ctx_release(WmiDetectCtx *wctx) {
    if (wctx && InterlockedDecrement(&wctx->ref_count) == 0) {
        free(wctx);
    }
}

static DWORD WINAPI WmiDetectThreadProc(LPVOID lpParam) {
    WmiDetectCtx *wctx = (WmiDetectCtx *)lpParam;
    query_wmi_session(wctx->detected, &wctx->detected_count,
                      wctx->wmi_names, &wctx->wmi_names_count, MAX_APP_MONITORS,
                      wctx->ccd_targets, wctx->ccd_count,
                      wctx->active_edids, wctx->active_edids_count);
    wmi_ctx_release(wctx);
    return 0;
}

void brightness_refresh_monitors(void) {
    ensure_bri_locks();
    EnterCriticalSection(&g_refreshLock);

    MonitorInfo *detected = (MonitorInfo *)calloc(MAX_APP_MONITORS, sizeof(MonitorInfo));
    WmiIdEntry *wmi_names = (WmiIdEntry *)calloc(MAX_APP_MONITORS, sizeof(WmiIdEntry));
    CcdTargetInfo *ccd_targets = (CcdTargetInfo *)calloc(MAX_APP_MONITORS, sizeof(CcdTargetInfo));
    if (!detected || !wmi_names || !ccd_targets) {
        free(detected);
        free(wmi_names);
        free(ccd_targets);
        LeaveCriticalSection(&g_refreshLock);
        return;
    }

    int detected_count = 0;
    int wmi_names_count = 0;
    int ccd_count = query_ccd_active_targets(ccd_targets, MAX_APP_MONITORS);
    bool wmi_timed_out = false;
    bool wmi_failed = false;

    WmiDetectCtx *wctx = (WmiDetectCtx *)calloc(1, sizeof(WmiDetectCtx));
    if (wctx) {
        wctx->ccd_count = ccd_count;
        if (ccd_count > 0) {
            memcpy(wctx->ccd_targets, ccd_targets, (size_t)ccd_count * sizeof(CcdTargetInfo));
        }
        wctx->active_edids_count = get_active_desktop_map(wctx->active_edids, MAX_APP_MONITORS);
        wctx->ref_count = 2;
        HANDLE hWmi = CreateThread(NULL, 0, WmiDetectThreadProc, wctx, 0, NULL);
        if (hWmi) {
            if (WaitForSingleObject(hWmi, 4000) == WAIT_OBJECT_0) {
                if (wctx->detected_count > 0) {
                    int n = wctx->detected_count;
                    if (n > MAX_APP_MONITORS) n = MAX_APP_MONITORS;
                    memcpy(detected, wctx->detected, (size_t)n * sizeof(MonitorInfo));
                    detected_count = n;
                }
                if (wctx->wmi_names_count > 0) {
                    int n = wctx->wmi_names_count;
                    if (n > MAX_APP_MONITORS) n = MAX_APP_MONITORS;
                    memcpy(wmi_names, wctx->wmi_names, (size_t)n * sizeof(WmiIdEntry));
                    wmi_names_count = n;
                }
            } else {
                wmi_timed_out = true;
                daemon_log("brightness: WMI detection timed out after 4s; preserving previously known internal panels");
                EnterCriticalSection(&g_cs);
                for (int k = 0; k < g_monitorCount && detected_count < MAX_APP_MONITORS; k++) {
                    if (!g_monitors[k].is_internal) continue;
                    bool attached = (ccd_count == 0);
                    const wchar_t *mapped_dev = NULL;
                    for (int c = 0; c < ccd_count; c++) {
                        if (ccd_targets[c].is_internal) {
                            attached = true;
                            mapped_dev = ccd_targets[c].gdi_device;
                            break;
                        }
                    }
                    if (attached) {
                        detected[detected_count] = g_monitors[k];
                        if (mapped_dev && *mapped_dev) {
                            wcsncpy(detected[detected_count].desktop_device, mapped_dev, 63);
                        }
                        detected_count++;
                    }
                }
                LeaveCriticalSection(&g_cs);
            }
            CloseHandle(hWmi);
            wmi_ctx_release(wctx);
        } else {
            wmi_failed = true;
            free(wctx);
        }
    } else {
        wmi_failed = true;
    }

    EnterCriticalSection(&g_cs);
    InterlockedIncrement(&g_monitorGeneration);
    LeaveCriticalSection(&g_cs);

    EnterCriticalSection(&g_physLock);
    cleanup_physical_monitors_locked();

    DetectEnumCtx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.out_mons = detected;
    ctx.io_count = &detected_count;
    ctx.wmi_names = wmi_names;
    ctx.wmi_names_count = wmi_names_count;
    ctx.ccd_targets = ccd_targets;
    ctx.ccd_count = ccd_count;
    EnumDisplayMonitors(NULL, NULL, EnumMonitorsProc, (LPARAM)&ctx);

    LeaveCriticalSection(&g_physLock);

    InterlockedExchange(&g_lastRefreshNeedsRetry, (ctx.had_probe_failure || wmi_timed_out || wmi_failed) ? 1 : 0);

    /* Measure raw auto-detected diagonal size per connected display outside locks */
    for (int i = 0; i < detected_count && i < MAX_APP_MONITORS; i++) {
        if (detected[i].desktop_device[0]) {
            detected[i].auto_diagonal_inches =
                taskbar_engine_measure_device_diagonal_inches(detected[i].desktop_device);
        }
    }

    /* 3. Merge nicknames & KnownMonitors (outside g_cs / g_physLock) */
    sync_detected_monitors_with_settings(detected, detected_count);

    /* 4. Atomically publish new monitor array while preserving DDC caches */
    if (detected_count > MAX_APP_MONITORS) detected_count = MAX_APP_MONITORS;

    EnterCriticalSection(&g_cs);
    DdcExtraState new_extra[MAX_APP_MONITORS];
    memset(new_extra, 0, sizeof(new_extra));

    for (int i = 0; i < detected_count; i++) {
        for (int old = 0; old < g_monitorCount; old++) {
            if (_stricmp(g_monitors[old].hardware_id, detected[i].hardware_id) == 0 ||
                (!detected[i].is_internal && detected[i].legacy_id[0] &&
                 _stricmp(g_monitors[old].hardware_id, detected[i].legacy_id) == 0)) {
                new_extra[i] = g_extra[old];
                /* Drop stale queued writes and force fresh reads when supported,
                   while keeping cached_power / contrast / volume fallbacks */
                new_extra[i].pending_contrast = false;
                new_extra[i].pending_volume = false;
                new_extra[i].pending_power = false;
                new_extra[i].last_contrast_ms = 0;
                new_extra[i].last_volume_ms = 0;
                break;
            }
        }
    }

    memset(g_monitors, 0, sizeof(g_monitors));
    if (detected_count > 0) {
        memcpy(g_monitors, detected, sizeof(MonitorInfo) * (size_t)detected_count);
    }
    memcpy(g_extra, new_extra, sizeof(g_extra));
    g_monitorCount = detected_count;
    for (int i = 0; i < g_monitorCount; i++) {
        g_targetBrightness[i] = g_monitors[i].current_brightness;
        g_pendingWrite[i] = false;
        daemon_log("brightness: mon[%d] id='%s' name='%ls' internal=%d phys=%p cur=%d",
                   i, g_monitors[i].hardware_id, g_monitors[i].display_name,
                   g_monitors[i].is_internal, g_monitors[i].physical_handle, g_monitors[i].current_brightness);
    }
    daemon_log("brightness: total detected monitors=%d", g_monitorCount);
    LeaveCriticalSection(&g_cs);
    free(detected);
    free(wmi_names);
    free(ccd_targets);
    LeaveCriticalSection(&g_refreshLock);
}

typedef struct {
    IWbemServices *pSvc;
    IWbemClassObject *pInParamsDef;
    BSTR bstrMethod;
    BSTR bstrPath;
    wchar_t cached_instance[256];
    LONG cached_gen;
} WmiWorkerCache;

static void wmi_cache_reset(WmiWorkerCache *c) {
    if (!c) return;
    if (c->bstrPath) {
        SysFreeString(c->bstrPath);
        c->bstrPath = NULL;
    }
    if (c->bstrMethod) {
        SysFreeString(c->bstrMethod);
        c->bstrMethod = NULL;
    }
    if (c->pInParamsDef) {
        IWbemClassObject_Release(c->pInParamsDef);
        c->pInParamsDef = NULL;
    }
    if (c->pSvc) {
        IWbemServices_Release(c->pSvc);
        c->pSvc = NULL;
    }
    c->cached_instance[0] = L'\0';
    c->cached_gen = 0;
}

static bool wmi_cache_ensure(WmiWorkerCache *c, const wchar_t *target_instance, LONG gen, bool log_errors) {
    if (!c) return false;
    const wchar_t *want_inst = (target_instance && target_instance[0]) ? target_instance : L"";

    if (c->pSvc && c->cached_gen != gen) {
        wmi_cache_reset(c);
    }

    if (c->pSvc && c->pInParamsDef && c->bstrMethod && c->bstrPath &&
        _wcsicmp(c->cached_instance, want_inst) == 0) {
        return true;
    }

    if (!c->pSvc || !c->pInParamsDef || !c->bstrMethod) {
        wmi_cache_reset(c);

        IWbemLocator *pLoc = NULL;
        HRESULT hr = CoCreateInstance(&CLSID_WbemLocator, 0, CLSCTX_INPROC_SERVER,
                                      &IID_IWbemLocator, (LPVOID *)&pLoc);
        if (FAILED(hr) || !pLoc) {
            if (log_errors) {
                daemon_log_error("set_wmi_brightness_val: CoCreateInstance(WbemLocator) failed hr=0x%08lX",
                                 (unsigned long)hr);
            }
            return false;
        }

        BSTR bstrNamespace = SysAllocString(L"ROOT\\WMI");
        IWbemServices *pSvc = NULL;
        if (!bstrNamespace) {
            IWbemLocator_Release(pLoc);
            return false;
        }
        hr = IWbemLocator_ConnectServer(pLoc, bstrNamespace, NULL, NULL, 0, 0, 0, 0, &pSvc);
        SysFreeString(bstrNamespace);
        IWbemLocator_Release(pLoc);

        if (FAILED(hr) || !pSvc) {
            if (log_errors) {
                daemon_log_error("set_wmi_brightness_val: ConnectServer(ROOT\\WMI) failed hr=0x%08lX",
                                 (unsigned long)hr);
            }
            return false;
        }

        CoSetProxyBlanket((IUnknown *)pSvc, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, NULL,
                          RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, NULL, EOAC_NONE);

        BSTR bstrClassName = SysAllocString(L"WmiMonitorBrightnessMethods");
        IWbemClassObject *pClass = NULL;
        if (!bstrClassName) {
            IWbemServices_Release(pSvc);
            return false;
        }
        hr = IWbemServices_GetObject(pSvc, bstrClassName, 0, NULL, &pClass, NULL);
        SysFreeString(bstrClassName);

        if (FAILED(hr) || !pClass) {
            if (log_errors) {
                daemon_log_error("set_wmi_brightness_val: GetObject(WmiMonitorBrightnessMethods) failed hr=0x%08lX",
                                 (unsigned long)hr);
            }
            IWbemServices_Release(pSvc);
            return false;
        }

        BSTR bstrMethod = SysAllocString(L"WmiSetBrightness");
        IWbemClassObject *pInParamsDef = NULL;
        if (!bstrMethod) {
            IWbemClassObject_Release(pClass);
            IWbemServices_Release(pSvc);
            return false;
        }
        hr = IWbemClassObject_GetMethod(pClass, bstrMethod, 0, &pInParamsDef, NULL);
        IWbemClassObject_Release(pClass);

        if (FAILED(hr) || !pInParamsDef) {
            if (log_errors) {
                daemon_log_error("set_wmi_brightness_val: GetMethod(WmiSetBrightness) failed hr=0x%08lX",
                                 (unsigned long)hr);
            }
            SysFreeString(bstrMethod);
            IWbemServices_Release(pSvc);
            return false;
        }

        c->pSvc = pSvc;
        c->pInParamsDef = pInParamsDef;
        c->bstrMethod = bstrMethod;
        c->cached_gen = gen;
    }

    if (c->bstrPath) {
        SysFreeString(c->bstrPath);
        c->bstrPath = NULL;
    }
    c->cached_instance[0] = L'\0';

    BSTR bstrQuery = SysAllocString(L"SELECT * FROM WmiMonitorBrightnessMethods");
    BSTR bstrWQL = SysAllocString(L"WQL");
    if (!bstrQuery || !bstrWQL) {
        if (bstrQuery) SysFreeString(bstrQuery);
        if (bstrWQL) SysFreeString(bstrWQL);
        return false;
    }

    IEnumWbemClassObject *pEnum = NULL;
    HRESULT hr = IWbemServices_ExecQuery(c->pSvc, bstrWQL, bstrQuery,
                                         WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, NULL, &pEnum);
    SysFreeString(bstrQuery);
    SysFreeString(bstrWQL);

    if (FAILED(hr) || !pEnum) {
        if (log_errors) {
            daemon_log_error("set_wmi_brightness_val: ExecQuery(WmiMonitorBrightnessMethods) failed hr=0x%08lX",
                             (unsigned long)hr);
        }
        return false;
    }

    IWbemClassObject *pObj = NULL;
    IWbemClassObject *pBestObj = NULL;
    ULONG uRet = 0;
    while (IEnumWbemClassObject_Next(pEnum, WBEM_INFINITE, 1, &pObj, &uRet) == S_OK && uRet == 1) {
        if (want_inst[0]) {
            VARIANT vtInst;
            VariantInit(&vtInst);
            IWbemClassObject_Get(pObj, L"InstanceName", 0, &vtInst, 0, 0);
            bool matched = (vtInst.vt == VT_BSTR && vtInst.bstrVal &&
                            _wcsicmp(vtInst.bstrVal, want_inst) == 0);
            VariantClear(&vtInst);
            if (matched) {
                if (pBestObj) IWbemClassObject_Release(pBestObj);
                pBestObj = pObj;
                break;
            }
            if (!pBestObj) {
                pBestObj = pObj;
            } else {
                IWbemClassObject_Release(pObj);
            }
        } else if (!pBestObj) {
            pBestObj = pObj;
        } else {
            IWbemClassObject_Release(pObj);
        }
    }
    IEnumWbemClassObject_Release(pEnum);

    if (!pBestObj) {
        if (log_errors) {
            daemon_log_error("set_wmi_brightness_val: no WmiMonitorBrightnessMethods instance found");
        }
        return false;
    }

    VARIANT vPath;
    VariantInit(&vPath);
    hr = IWbemClassObject_Get(pBestObj, L"__PATH", 0, &vPath, 0, 0);
    IWbemClassObject_Release(pBestObj);

    if (FAILED(hr) || vPath.vt != VT_BSTR || !vPath.bstrVal) {
        if (log_errors) {
            daemon_log_error("set_wmi_brightness_val: failed to read __PATH hr=0x%08lX vt=%u",
                             (unsigned long)hr, (unsigned int)vPath.vt);
        }
        VariantClear(&vPath);
        return false;
    }

    c->bstrPath = SysAllocString(vPath.bstrVal);
    VariantClear(&vPath);
    if (!c->bstrPath) {
        return false;
    }

    wcsncpy(c->cached_instance, want_inst, 255);
    c->cached_instance[255] = L'\0';
    c->cached_gen = gen;
    return true;
}

static void set_wmi_brightness_val(WmiWorkerCache *cache, const wchar_t *target_instance, LONG gen, int val) {
    if (!cache) return;

    for (int attempt = 0; attempt < 2; attempt++) {
        bool reusing = (cache->pSvc != NULL && cache->cached_gen == gen);
        bool log_errors = (!reusing || attempt > 0);

        if (!wmi_cache_ensure(cache, target_instance, gen, log_errors)) {
            wmi_cache_reset(cache);
            if (attempt == 0 && reusing) {
                continue;
            }
            return;
        }

        IWbemClassObject *pInParams = NULL;
        HRESULT hrSpawn = IWbemClassObject_SpawnInstance(cache->pInParamsDef, 0, &pInParams);
        if (FAILED(hrSpawn) || !pInParams) {
            wmi_cache_reset(cache);
            if (attempt == 0 && reusing) {
                continue;
            }
            daemon_log_error("set_wmi_brightness_val: SpawnInstance failed hr=0x%08lX",
                             (unsigned long)hrSpawn);
            return;
        }

        VARIANT vTimeout, vBright;
        VariantInit(&vTimeout);
        vTimeout.vt = VT_I4;
        vTimeout.lVal = 0;

        VariantInit(&vBright);
        vBright.vt = VT_UI1;
        vBright.bVal = (BYTE)val;

        HRESULT hrPutT = IWbemClassObject_Put(pInParams, L"Timeout", 0, &vTimeout, 0);
        HRESULT hrPutB = IWbemClassObject_Put(pInParams, L"Brightness", 0, &vBright, 0);
        VariantClear(&vTimeout);
        VariantClear(&vBright);

        if (FAILED(hrPutT) || FAILED(hrPutB)) {
            IWbemClassObject_Release(pInParams);
            daemon_log_error("set_wmi_brightness_val: Put failed hrT=0x%08lX hrB=0x%08lX",
                             (unsigned long)hrPutT, (unsigned long)hrPutB);
            return;
        }

        HRESULT hrExec = IWbemServices_ExecMethod(cache->pSvc, cache->bstrPath, cache->bstrMethod,
                                                  0, NULL, pInParams, NULL, NULL);
        IWbemClassObject_Release(pInParams);

        if (SUCCEEDED(hrExec)) {
            return;
        }

        wmi_cache_reset(cache);
        if (attempt == 0 && reusing) {
            daemon_log("set_wmi_brightness_val: stale WMI proxy (hr=0x%08lX), reconnecting",
                       (unsigned long)hrExec);
            continue;
        }
        daemon_log_error("set_wmi_brightness_val: ExecMethod failed hr=0x%08lX (val=%d)",
                         (unsigned long)hrExec, val);
        return;
    }
}

typedef struct {
    wchar_t device_name[256];
    int physical_index;
    bool has_old_handle;
    HANDLE old_handle;
    HANDLE result;
    bool found;
} ReacquireCtx;

static BOOL CALLBACK ReacquireEnumProc(HMONITOR hMon, HDC hdc, LPRECT lpRect, LPARAM lParam) {
    (void)hdc; (void)lpRect;
    ReacquireCtx *ctx = (ReacquireCtx *)lParam;
    MONITORINFOEXW mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(hMon, (LPMONITORINFO)&mi)) return TRUE;

    if (wcscmp(mi.szDevice, ctx->device_name) == 0) {
        DWORD count = 0;
        if (GetNumberOfPhysicalMonitorsFromHMONITOR(hMon, &count) && count > 0) {
            PHYSICAL_MONITOR *pms = (PHYSICAL_MONITOR *)malloc(sizeof(PHYSICAL_MONITOR) * count);
            if (pms) {
                if (GetPhysicalMonitorsFromHMONITOR(hMon, count, pms)) {
                    int idx = ctx->physical_index;
                    if (idx < 0) idx = 0;
                    if (idx >= (int)count) idx = (int)count - 1;

                    bool stored = false;
                    if (ctx->has_old_handle) {
                        for (DWORD s = 0; s < g_allocatedPhysCount; s++) {
                            if (g_allocatedPhys[s].hPhysicalMonitor == ctx->old_handle) {
                                DestroyPhysicalMonitors(1, &g_allocatedPhys[s]);
                                g_allocatedPhys[s] = pms[idx];
                                stored = true;
                                break;
                            }
                        }
                    }
                    if (!stored && g_allocatedPhysCount < sizeof(g_allocatedPhys) / sizeof(g_allocatedPhys[0])) {
                        g_allocatedPhys[g_allocatedPhysCount++] = pms[idx];
                        stored = true;
                    }

                    if (stored) {
                        ctx->result = pms[idx].hPhysicalMonitor;
                        ctx->found = true;
                    } else {
                        DestroyPhysicalMonitors(1, &pms[idx]);
                    }

                    for (DWORD k = 0; k < count; k++) {
                        if ((int)k != idx) {
                            DestroyPhysicalMonitors(1, &pms[k]);
                        }
                    }
                }
                free(pms);
            }
        }
        return FALSE;
    }
    return TRUE;
}

static bool reacquire_physical_handle_locked(int monitor_idx, const wchar_t *dev_name, int phys_idx,
                                             bool has_old, HANDLE old_handle, LONG gen, HANDLE *out_handle) {
    if (InterlockedCompareExchange(&g_workerStop, 0, 0) != 0) return false;
    if (InterlockedCompareExchange(&g_monitorGeneration, 0, 0) != gen) return false;

    ReacquireCtx ctx;
    memset(&ctx, 0, sizeof(ctx));
    wcsncpy(ctx.device_name, dev_name, 255);
    ctx.physical_index = phys_idx;
    ctx.has_old_handle = has_old;
    ctx.old_handle = old_handle;

    EnumDisplayMonitors(NULL, NULL, ReacquireEnumProc, (LPARAM)&ctx);
    if (ctx.found) {
        EnterCriticalSection(&g_cs);
        if (InterlockedCompareExchange(&g_monitorGeneration, 0, 0) == gen &&
            monitor_idx >= 0 && monitor_idx < g_monitorCount) {
            g_monitors[monitor_idx].physical_handle = ctx.result;
            g_monitors[monitor_idx].has_physical_handle = true;
        }
        LeaveCriticalSection(&g_cs);
        *out_handle = ctx.result;
        return true;
    }
    return false;
}

int ddc_scale_from_raw(DWORD raw_cur, DWORD raw_max) {
    if (raw_max == 0) return 50;
    if (raw_cur >= raw_max) return 100;
    int val;
    if (raw_max == 100) {
        val = (int)raw_cur;
    } else {
        val = (int)(((unsigned long long)raw_cur * 100ULL + (raw_max / 2ULL)) / raw_max);
    }
    if (val < 0) val = 0;
    if (val > 100) val = 100;
    return val;
}

DWORD ddc_scale_to_raw(int pct, DWORD raw_max) {
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    if (raw_max == 0 || raw_max == 100) return (DWORD)pct;
    return (DWORD)(((unsigned long long)pct * (unsigned long long)raw_max + 50ULL) / 100ULL);
}

int ddc_compute_next_value(int current_val, int action, int value, int min_val, int max_val) {
    int next = current_val;
    if (action == SHORTCUT_INCREASE) next = current_val + value;
    else if (action == SHORTCUT_DECREASE) next = current_val - value;
    else if (action == SHORTCUT_SET_TO) next = value;
    if (next < min_val) next = min_val;
    if (next > max_val) next = max_val;
    return next;
}

static bool ddc_read_vcp_pct_locked(int mon_idx, HANDLE *io_phys, const wchar_t *dev_name, int phys_idx, LONG gen,
                                    BYTE vcp_code, bool allow_contrast_hl, int *out_pct, DWORD *out_max) {
    MC_VCP_CODE_TYPE pvct;
    DWORD cur = 0, vmax = 0;
    BOOL ok = GetVCPFeatureAndVCPFeatureReply(*io_phys, vcp_code, &pvct, &cur, &vmax);
    if (!ok && allow_contrast_hl) {
        DWORD minC = 0, curC = 0, maxC = 0;
        if (GetMonitorContrast(*io_phys, &minC, &curC, &maxC) && maxC > minC) {
            DWORD adj = (curC > minC) ? (curC - minC) : 0;
            *out_pct = ddc_scale_from_raw(adj, maxC - minC);
            *out_max = 100;
            return true;
        }
    }
    if (!ok) {
        HANDLE fresh = NULL;
        if (reacquire_physical_handle_locked(mon_idx, dev_name, phys_idx, true, *io_phys, gen, &fresh)) {
            *io_phys = fresh;
            ok = GetVCPFeatureAndVCPFeatureReply(*io_phys, vcp_code, &pvct, &cur, &vmax);
            if (!ok && allow_contrast_hl) {
                DWORD minC = 0, curC = 0, maxC = 0;
                if (GetMonitorContrast(*io_phys, &minC, &curC, &maxC) && maxC > minC) {
                    DWORD adj = (curC > minC) ? (curC - minC) : 0;
                    *out_pct = ddc_scale_from_raw(adj, maxC - minC);
                    *out_max = 100;
                    return true;
                }
            }
        }
    }
    if (ok && vmax > 0) {
        *out_pct = ddc_scale_from_raw(cur, vmax);
        *out_max = vmax;
        return true;
    }
    return false;
}

static bool ddc_write_vcp_pct_locked(int mon_idx, HANDLE *io_phys, const wchar_t *dev_name, int phys_idx, LONG gen,
                                     BYTE vcp_code, bool allow_contrast_hl, int target_pct, DWORD vcp_max) {
    DWORD raw = ddc_scale_to_raw(target_pct, vcp_max);
    BOOL ok = SetVCPFeature(*io_phys, vcp_code, raw);
    if (!ok && allow_contrast_hl) {
        DWORD minC = 0, curC = 0, maxC = 100;
        DWORD hl_target = (DWORD)target_pct;
        if (GetMonitorContrast(*io_phys, &minC, &curC, &maxC) && maxC > minC) {
            hl_target = minC + ddc_scale_to_raw(target_pct, maxC - minC);
        }
        ok = SetMonitorContrast(*io_phys, hl_target);
    }
    if (!ok) {
        HANDLE fresh = NULL;
        if (reacquire_physical_handle_locked(mon_idx, dev_name, phys_idx, true, *io_phys, gen, &fresh)) {
            *io_phys = fresh;
            ok = SetVCPFeature(*io_phys, vcp_code, raw);
            if (!ok && allow_contrast_hl) {
                DWORD minC = 0, curC = 0, maxC = 100;
                DWORD hl_target = (DWORD)target_pct;
                if (GetMonitorContrast(*io_phys, &minC, &curC, &maxC) && maxC > minC) {
                    hl_target = minC + ddc_scale_to_raw(target_pct, maxC - minC);
                }
                ok = SetMonitorContrast(*io_phys, hl_target);
            }
        }
    }
    return ok != FALSE;
}

static void process_ddc_continuous_locked(int mon_idx, HANDLE *io_phys, const wchar_t *dev_name, int phys_idx, LONG gen,
                                          BYTE vcp_code, const char *label, bool allow_contrast_hl,
                                          bool has_cache, int cached_val, DWORD cached_max, ULONGLONG last_ms,
                                          bool is_set, int pending_val,
                                          int *out_new_val, DWORD *out_new_max, bool *out_updated) {
    *out_updated = false;
    ULONGLONG now = GetTickCount64();
    DWORD vcp_max = (cached_max > 0) ? cached_max : 100;
    int base_val = cached_val;

    if (!is_set) {
        if (!has_cache || (now - last_ms) > 2000ULL) {
            int hw_pct = 0;
            DWORD hw_max = 100;
            if (ddc_read_vcp_pct_locked(mon_idx, io_phys, dev_name, phys_idx, gen, vcp_code, allow_contrast_hl, &hw_pct, &hw_max)) {
                base_val = hw_pct;
                vcp_max = hw_max;
            } else if (!has_cache) {
                daemon_log("BrightnessWorker: mon[%d] %s VCP 0x%02X read unsupported/failed", mon_idx, label, vcp_code);
                return;
            }
        }
    } else if (!has_cache) {
        int hw_pct = 0;
        DWORD hw_max = 100;
        if (ddc_read_vcp_pct_locked(mon_idx, io_phys, dev_name, phys_idx, gen, vcp_code, allow_contrast_hl, &hw_pct, &hw_max)) {
            vcp_max = hw_max;
        }
    }

    int target = is_set ? pending_val : (base_val + pending_val);
    if (target < 0) target = 0;
    if (target > 100) target = 100;

    bool ok = ddc_write_vcp_pct_locked(mon_idx, io_phys, dev_name, phys_idx, gen, vcp_code, allow_contrast_hl, target, vcp_max);
    daemon_log("BrightnessWorker: mon[%d] %s (0x%02X) target=%d ok=%d", mon_idx, label, vcp_code, target, ok);
    if (ok) {
        *out_new_val = target;
        *out_new_max = vcp_max;
        *out_updated = true;
    }
    if (InterlockedCompareExchange(&g_workerStop, 0, 0) == 0) Sleep(30);
}

static DWORD WINAPI BrightnessWorkerProc(LPVOID lpParam) {
    (void)lpParam;
    HRESULT hrCom = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    bool need_co_uninit = (hrCom == S_OK || hrCom == S_FALSE);
    WmiWorkerCache wmi_cache;
    memset(&wmi_cache, 0, sizeof(wmi_cache));

    while (!InterlockedCompareExchange(&g_workerStop, 0, 0)) {
        if (!g_hWriteEvent || WaitForSingleObject(g_hWriteEvent, INFINITE) != WAIT_OBJECT_0) {
            break;
        }
        if (InterlockedCompareExchange(&g_workerStop, 0, 0)) break;

        if (wmi_cache.pSvc &&
            wmi_cache.cached_gen != InterlockedCompareExchange(&g_monitorGeneration, 0, 0)) {
            wmi_cache_reset(&wmi_cache);
        }

        for (int i = 0; i < MAX_APP_MONITORS; i++) {
            if (InterlockedCompareExchange(&g_workerStop, 0, 0)) break;

            bool pending_bri = false;
            int target_bri = 50;
            bool is_internal = false;
            bool has_phys = false;
            bool use_hl_bri = false;
            HANDLE phys = NULL;
            wchar_t dev_name[256] = L"";
            wchar_t wmi_inst[256] = L"";
            int phys_idx = 0;
            int min_bri = 0, max_bri = 100;
            LONG gen = 0;

            bool pending_con = false, con_is_set = false, has_con_cache = false;
            int con_pending_val = 0, con_cached_val = 50;
            DWORD con_max = 100;
            ULONGLONG con_last_ms = 0;

            bool pending_vol = false, vol_is_set = false, has_vol_cache = false;
            int vol_pending_val = 0, vol_cached_val = 50;
            DWORD vol_max = 100;
            ULONGLONG vol_last_ms = 0;

            bool pending_pwr = false, has_pwr_cache = false;
            int pwr_action = SHORTCUT_SET_TO, pwr_val = 4, pwr_cached = 1;

            bool pending_inp = false;
            int inp_val = 0x0F;

            EnterCriticalSection(&g_cs);
            if (i < g_monitorCount) {
                is_internal = g_monitors[i].is_internal;
                has_phys = g_monitors[i].has_physical_handle;
                use_hl_bri = g_monitors[i].use_high_level_bri;
                phys = g_monitors[i].physical_handle;
                wcsncpy(dev_name, g_monitors[i].device_name, 255);
                wcsncpy(wmi_inst, g_monitors[i].wmi_instance_name, 255);
                phys_idx = g_monitors[i].physical_index;
                min_bri = g_monitors[i].min_brightness;
                max_bri = g_monitors[i].max_brightness;
                gen = g_monitorGeneration;

                if (g_pendingWrite[i]) {
                    pending_bri = true;
                    target_bri = g_targetBrightness[i];
                    g_pendingWrite[i] = false;
                }
                if (g_extra[i].pending_contrast) {
                    pending_con = true;
                    con_is_set = g_extra[i].contrast_is_set;
                    con_pending_val = g_extra[i].pending_contrast_val;
                    has_con_cache = g_extra[i].has_contrast_cache;
                    con_cached_val = g_extra[i].cached_contrast;
                    con_max = g_extra[i].contrast_max;
                    con_last_ms = g_extra[i].last_contrast_ms;
                    g_extra[i].pending_contrast = false;
                }
                if (g_extra[i].pending_volume) {
                    pending_vol = true;
                    vol_is_set = g_extra[i].volume_is_set;
                    vol_pending_val = g_extra[i].pending_volume_val;
                    has_vol_cache = g_extra[i].has_volume_cache;
                    vol_cached_val = g_extra[i].cached_volume;
                    vol_max = g_extra[i].volume_max;
                    vol_last_ms = g_extra[i].last_volume_ms;
                    g_extra[i].pending_volume = false;
                }
                if (g_extra[i].pending_power) {
                    pending_pwr = true;
                    pwr_action = g_extra[i].pending_power_action;
                    pwr_val = g_extra[i].pending_power_val;
                    has_pwr_cache = g_extra[i].has_power_cache;
                    pwr_cached = g_extra[i].cached_power;
                    g_extra[i].pending_power = false;
                }
                if (g_extra[i].pending_input) {
                    pending_inp = true;
                    inp_val = g_extra[i].pending_input_val;
                    g_extra[i].pending_input = false;
                }
            }
            LeaveCriticalSection(&g_cs);

            if (!pending_bri && !pending_con && !pending_vol && !pending_pwr && !pending_inp) {
                continue;
            }

            EnterCriticalSection(&g_physLock);
            if (InterlockedCompareExchange(&g_workerStop, 0, 0) == 0 &&
                InterlockedCompareExchange(&g_monitorGeneration, 0, 0) == gen) {
                if (pending_bri) {
                    if (is_internal) {
                        daemon_log("BrightnessWorker: setting WMI brightness=%d", target_bri);
                        set_wmi_brightness_val(&wmi_cache, wmi_inst, gen, target_bri);
                        if (InterlockedCompareExchange(&g_workerStop, 0, 0) == 0) Sleep(15);
                    } else if (has_phys) {
                        DWORD raw_vcp = ddc_scale_to_raw(target_bri, (max_bri > 0) ? (DWORD)max_bri : 100);
                        DWORD raw_hl = (max_bri > min_bri)
                            ? ((DWORD)min_bri + ddc_scale_to_raw(target_bri, (DWORD)(max_bri - min_bri)))
                            : (DWORD)target_bri;
                        BOOL ok = FALSE;
                        DWORD err1 = 0, err2 = 0;
                        if (use_hl_bri) {
                            ok = SetMonitorBrightness(phys, raw_hl);
                            err2 = ok ? 0 : GetLastError();
                            if (!ok) {
                                ok = SetVCPFeature(phys, 0x10, raw_vcp);
                                err1 = ok ? 0 : GetLastError();
                            }
                        } else {
                            ok = SetVCPFeature(phys, 0x10, raw_vcp);
                            err1 = ok ? 0 : GetLastError();
                            if (!ok) {
                                ok = SetMonitorBrightness(phys, raw_hl);
                                err2 = ok ? 0 : GetLastError();
                            }
                        }
                        if (!ok) {
                            HANDLE fresh = NULL;
                            if (reacquire_physical_handle_locked(i, dev_name, phys_idx, has_phys, phys, gen, &fresh)) {
                                phys = fresh;
                                if (use_hl_bri) {
                                    ok = SetMonitorBrightness(fresh, raw_hl);
                                    if (!ok) ok = SetVCPFeature(fresh, 0x10, raw_vcp);
                                } else {
                                    ok = SetVCPFeature(fresh, 0x10, raw_vcp);
                                    if (!ok) ok = SetMonitorBrightness(fresh, raw_hl);
                                }
                                daemon_log("BrightnessWorker: reacquired handle=%p retry=%d", fresh, ok);
                            }
                        }
                        daemon_log("BrightnessWorker: mon[%d] phys=%p target=%d raw=%lu ok=%d (err1=%lu err2=%lu)",
                                   i, phys, target_bri, use_hl_bri ? raw_hl : raw_vcp, ok, err1, err2);
                        if (InterlockedCompareExchange(&g_workerStop, 0, 0) == 0) Sleep(30);
                    }
                }

                if (InterlockedCompareExchange(&g_workerStop, 0, 0) == 0 &&
                    InterlockedCompareExchange(&g_monitorGeneration, 0, 0) == gen &&
                    !is_internal && has_phys && pending_con) {
                    int new_con = 0;
                    DWORD new_max = 100;
                    bool updated = false;
                    process_ddc_continuous_locked(i, &phys, dev_name, phys_idx, gen,
                                                  0x12, "Contrast", true,
                                                  has_con_cache, con_cached_val, con_max, con_last_ms,
                                                  con_is_set, con_pending_val,
                                                  &new_con, &new_max, &updated);
                    if (updated) {
                        EnterCriticalSection(&g_cs);
                        if (InterlockedCompareExchange(&g_monitorGeneration, 0, 0) == gen && i < g_monitorCount) {
                            g_extra[i].has_contrast_cache = true;
                            g_extra[i].cached_contrast = new_con;
                            g_extra[i].contrast_max = new_max;
                            g_extra[i].last_contrast_ms = GetTickCount64();
                            g_monitors[i].current_contrast = new_con;
                        }
                        LeaveCriticalSection(&g_cs);
                        if (g_mainHwnd) PostMessageW(g_mainHwnd, WM_APP_SYNC_TIMER, 0, 0);
                    }
                }

                if (InterlockedCompareExchange(&g_workerStop, 0, 0) == 0 &&
                    InterlockedCompareExchange(&g_monitorGeneration, 0, 0) == gen &&
                    !is_internal && has_phys && pending_vol) {
                    int new_vol = 0;
                    DWORD new_max = 100;
                    bool updated = false;
                    process_ddc_continuous_locked(i, &phys, dev_name, phys_idx, gen,
                                                  0x62, "Speaker Volume", false,
                                                  has_vol_cache, vol_cached_val, vol_max, vol_last_ms,
                                                  vol_is_set, vol_pending_val,
                                                  &new_vol, &new_max, &updated);
                    if (updated) {
                        EnterCriticalSection(&g_cs);
                        if (InterlockedCompareExchange(&g_monitorGeneration, 0, 0) == gen && i < g_monitorCount) {
                            g_extra[i].has_volume_cache = true;
                            g_extra[i].cached_volume = new_vol;
                            g_extra[i].volume_max = new_max;
                            g_extra[i].last_volume_ms = GetTickCount64();
                            g_monitors[i].current_volume = new_vol;
                        }
                        LeaveCriticalSection(&g_cs);
                        if (g_mainHwnd) PostMessageW(g_mainHwnd, WM_APP_SYNC_TIMER, 0, 0);
                    }
                }

                if (InterlockedCompareExchange(&g_workerStop, 0, 0) == 0 &&
                    InterlockedCompareExchange(&g_monitorGeneration, 0, 0) == gen &&
                    !is_internal && has_phys && pending_pwr) {
                    int target_mode = pwr_val;
                    if (target_mode < 1 || target_mode > 5) target_mode = 4;

                    if (pwr_action == SHORTCUT_TOGGLE) {
                        MC_VCP_CODE_TYPE pvct;
                        DWORD cur = 0, vmax = 0;
                        BOOL rok = GetVCPFeatureAndVCPFeatureReply(phys, 0xD6, &pvct, &cur, &vmax);
                        if (!rok) {
                            HANDLE fresh = NULL;
                            if (reacquire_physical_handle_locked(i, dev_name, phys_idx, has_phys, phys, gen, &fresh)) {
                                phys = fresh;
                                rok = GetVCPFeatureAndVCPFeatureReply(phys, 0xD6, &pvct, &cur, &vmax);
                            }
                        }
                        if (rok) {
                            target_mode = (cur == 1) ? 4 : 1;
                        } else if (has_pwr_cache) {
                            target_mode = (pwr_cached == 1) ? 4 : 1;
                        } else {
                            target_mode = 4;
                        }
                    }

                    BOOL ok = SetVCPFeature(phys, 0xD6, (DWORD)target_mode);
                    if (!ok) {
                        HANDLE fresh = NULL;
                        if (reacquire_physical_handle_locked(i, dev_name, phys_idx, has_phys, phys, gen, &fresh)) {
                            phys = fresh;
                            ok = SetVCPFeature(phys, 0xD6, (DWORD)target_mode);
                        }
                    }
                    daemon_log("BrightnessWorker: mon[%d] PowerMode (0xD6) mode=%d ok=%d", i, target_mode, ok);
                    if (ok) {
                        EnterCriticalSection(&g_cs);
                        if (InterlockedCompareExchange(&g_monitorGeneration, 0, 0) == gen && i < g_monitorCount) {
                            g_extra[i].has_power_cache = true;
                            g_extra[i].cached_power = target_mode;
                        }
                        LeaveCriticalSection(&g_cs);
                    }
                    if (InterlockedCompareExchange(&g_workerStop, 0, 0) == 0) Sleep(30);
                }

                if (InterlockedCompareExchange(&g_workerStop, 0, 0) == 0 &&
                    InterlockedCompareExchange(&g_monitorGeneration, 0, 0) == gen &&
                    !is_internal && has_phys && pending_inp) {
                    int target_inp = inp_val;
                    if (target_inp < 1 || target_inp > 255) target_inp = 0x0F;
                    BOOL ok = SetVCPFeature(phys, 0x60, (DWORD)target_inp);
                    if (!ok) {
                        HANDLE fresh = NULL;
                        if (reacquire_physical_handle_locked(i, dev_name, phys_idx, has_phys, phys, gen, &fresh)) {
                            phys = fresh;
                            ok = SetVCPFeature(phys, 0x60, (DWORD)target_inp);
                        }
                    }
                    daemon_log("BrightnessWorker: mon[%d] InputSource (0x60) val=0x%02X ok=%d", i, target_inp, ok);
                    if (InterlockedCompareExchange(&g_workerStop, 0, 0) == 0) Sleep(30);
                }
            }
            LeaveCriticalSection(&g_physLock);
        }
    }

    wmi_cache_reset(&wmi_cache);
    if (need_co_uninit) CoUninitialize();
    return 0;
}

static DWORD WINAPI WmiBrightnessEventThreadProc(LPVOID lpParam) {
    (void)lpParam;
    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    bool need_co_uninit = (hr == S_OK || hr == S_FALSE);
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) {
        return 0;
    }

    IWbemLocator *pLoc = NULL;
    hr = CoCreateInstance(&CLSID_WbemLocator, 0, CLSCTX_INPROC_SERVER, &IID_IWbemLocator, (LPVOID *)&pLoc);
    if (FAILED(hr) || !pLoc) {
        if (need_co_uninit) CoUninitialize();
        return 0;
    }

    BSTR bstrNamespace = SysAllocString(L"ROOT\\WMI");
    IWbemServices *pSvc = NULL;
    hr = IWbemLocator_ConnectServer(pLoc, bstrNamespace, NULL, NULL, 0, 0, 0, 0, &pSvc);
    SysFreeString(bstrNamespace);

    if (SUCCEEDED(hr) && pSvc) {
        CoSetProxyBlanket((IUnknown *)pSvc, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, NULL,
                          RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, NULL, EOAC_NONE);

        BSTR bstrWQL = SysAllocString(L"WQL");
        BSTR bstrQuery = SysAllocString(L"SELECT * FROM WmiMonitorBrightnessEvent");
        IEnumWbemClassObject *pEnum = NULL;
        hr = IWbemServices_ExecNotificationQuery(pSvc, bstrWQL, bstrQuery,
                                                 WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY,
                                                 NULL, &pEnum);
        SysFreeString(bstrQuery);
        SysFreeString(bstrWQL);

        if (SUCCEEDED(hr) && pEnum) {
            CoSetProxyBlanket((IUnknown *)pEnum, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, NULL,
                              RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, NULL, EOAC_NONE);
            daemon_log("WmiBrightnessEvent: listening for external brightness changes");

            while (InterlockedCompareExchange(&g_workerStop, 0, 0) == 0) {
                IWbemClassObject *pObj = NULL;
                ULONG uRet = 0;
                hr = IEnumWbemClassObject_Next(pEnum, 1000, 1, &pObj, &uRet);
                if (hr == WBEM_S_TIMEDOUT) {
                    continue;
                }
                if (FAILED(hr)) {
                    daemon_log("WmiBrightnessEvent: Next failed hr=0x%08lX; stopping listener", hr);
                    break;
                }
                if (hr == S_OK && uRet == 1 && pObj) {
                    VARIANT vtInst, vtBri;
                    VariantInit(&vtInst);
                    VariantInit(&vtBri);
                    IWbemClassObject_Get(pObj, L"InstanceName", 0, &vtInst, 0, 0);
                    IWbemClassObject_Get(pObj, L"Brightness", 0, &vtBri, 0, 0);

                    const wchar_t *inst = (vtInst.vt == VT_BSTR && vtInst.bstrVal) ? vtInst.bstrVal : L"";
                    int level = -1;
                    if (vtBri.vt == VT_UI1) level = vtBri.bVal;
                    else if (vtBri.vt == VT_I4) level = vtBri.lVal;
                    else if (vtBri.vt == VT_UI4) level = (int)vtBri.ulVal;

                    if (level >= 0) {
                        if (level > 100) level = 100;
                        char matched_hw[128] = "";
                        bool updated = false;

                        EnterCriticalSection(&g_cs);
                        int internal_count = 0;
                        int only_internal_idx = -1;
                        int match_idx = -1;
                        for (int i = 0; i < g_monitorCount; i++) {
                            if (!g_monitors[i].is_internal || !g_monitors[i].supports_brightness) continue;
                            internal_count++;
                            only_internal_idx = i;
                            if (inst[0] && g_monitors[i].wmi_instance_name[0] &&
                                _wcsicmp(g_monitors[i].wmi_instance_name, inst) == 0) {
                                match_idx = i;
                                break;
                            }
                        }
                        if (match_idx < 0 && internal_count == 1) {
                            match_idx = only_internal_idx;
                        }
                        if (match_idx >= 0 && !g_pendingWrite[match_idx] &&
                            g_monitors[match_idx].current_brightness != level) {
                            g_monitors[match_idx].current_brightness = level;
                            g_targetBrightness[match_idx] = level;
                            settings_copy_str(matched_hw, sizeof(matched_hw), g_monitors[match_idx].hardware_id);
                            updated = true;
                        }
                        LeaveCriticalSection(&g_cs);

                        if (updated && InterlockedCompareExchange(&g_workerStop, 0, 0) == 0) {
                            HWND hNotify = g_mainHwnd;
                            if (hNotify && IsWindow(hNotify)) {
                                char *hw_copy = (char *)malloc(sizeof(matched_hw));
                                if (hw_copy) {
                                    memcpy(hw_copy, matched_hw, sizeof(matched_hw));
                                    if (!PostMessageW(hNotify, WM_APP_EXT_BRIGHTNESS_CHANGED,
                                                      (WPARAM)level, (LPARAM)hw_copy)) {
                                        free(hw_copy);
                                    }
                                }
                            }
                            daemon_log("WmiBrightnessEvent: synced '%s' -> %d%%", matched_hw, level);
                        }
                    }

                    VariantClear(&vtInst);
                    VariantClear(&vtBri);
                    IWbemClassObject_Release(pObj);
                }
            }
            IEnumWbemClassObject_Release(pEnum);
        } else {
            daemon_log("WmiBrightnessEvent: ExecNotificationQuery unavailable (hr=0x%08lX)", hr);
        }
        IWbemServices_Release(pSvc);
    }

    IWbemLocator_Release(pLoc);
    if (need_co_uninit) CoUninitialize();
    return 0;
}

void brightness_init(HWND main_hwnd, AppSettings *settings) {
    ensure_bri_locks();
    g_mainHwnd = main_hwnd;
    g_settings = settings;
    g_hWriteEvent = CreateEventW(NULL, FALSE, FALSE, NULL);
    InterlockedExchange(&g_workerStop, 0);
    brightness_refresh_monitors();

    if (g_hWriteEvent) {
        g_hWorkerThread = CreateThread(NULL, 0, BrightnessWorkerProc, NULL, 0, NULL);
    }
    g_hWmiEventThread = CreateThread(NULL, 0, WmiBrightnessEventThreadProc, NULL, 0, NULL);
}

void brightness_cleanup(void) {
    InterlockedIncrement(&g_monitorGeneration);
    InterlockedExchange(&g_workerStop, 1);
    if (g_hWriteEvent) SetEvent(g_hWriteEvent);

    bool thread_exited = true;
    if (g_hWorkerThread) {
        DWORD waitRes = WaitForSingleObject(g_hWorkerThread, 5000);
        if (waitRes != WAIT_OBJECT_0) {
            thread_exited = false;
            daemon_log("brightness_cleanup: worker thread did not exit within 5s; skipping handle teardown");
        }
        CloseHandle(g_hWorkerThread);
        g_hWorkerThread = NULL;
    }

    if (g_hWmiEventThread) {
        DWORD waitRes = WaitForSingleObject(g_hWmiEventThread, 2500);
        if (waitRes != WAIT_OBJECT_0) {
            thread_exited = false;
            daemon_log("brightness_cleanup: WMI event thread did not exit within 2.5s; skipping handle teardown");
        }
        CloseHandle(g_hWmiEventThread);
        g_hWmiEventThread = NULL;
    }

    if (thread_exited) {
        if (g_hWriteEvent) {
            CloseHandle(g_hWriteEvent);
            g_hWriteEvent = NULL;
        }
        ensure_bri_locks();
        EnterCriticalSection(&g_cs);
        memset(g_monitors, 0, sizeof(g_monitors));
        g_monitorCount = 0;
        g_idleDimmed = false;
        g_idleSavedCount = 0;
        LeaveCriticalSection(&g_cs);

        EnterCriticalSection(&g_physLock);
        cleanup_physical_monitors_locked();
        LeaveCriticalSection(&g_physLock);
    }
    g_settings = NULL;
    g_mainHwnd = NULL;
}

int brightness_get_count(void) {
    ensure_bri_locks();
    int count = 0;
    EnterCriticalSection(&g_cs);
    count = g_monitorCount;
    LeaveCriticalSection(&g_cs);
    return count;
}

bool brightness_get_info(int index, MonitorInfo *out_info) {
    if (!out_info) return false;
    ensure_bri_locks();
    bool ok = false;
    EnterCriticalSection(&g_cs);
    if (index >= 0 && index < g_monitorCount) {
        memcpy(out_info, &g_monitors[index], sizeof(MonitorInfo));
        ok = true;
    }
    LeaveCriticalSection(&g_cs);
    return ok;
}

static void normalize_clamp_pair(int *cmin, int *cmax) {
    int lo = *cmin;
    int hi = *cmax;
    if (lo < 0) lo = 0;
    if (lo > 100) lo = 100;
    if (hi < 0) hi = 0;
    if (hi > 100) hi = 100;
    if (lo > hi) {
        int tmp = lo;
        lo = hi;
        hi = tmp;
    }
    *cmin = lo;
    *cmax = hi;
}

int brightness_clamp_hw(int val, int clamp_min, int clamp_max) {
    normalize_clamp_pair(&clamp_min, &clamp_max);
    if (val < clamp_min) return clamp_min;
    if (val > clamp_max) return clamp_max;
    return val;
}

int brightness_hw_to_ui(int hw_val, int clamp_min, int clamp_max, bool scale_mode) {
    normalize_clamp_pair(&clamp_min, &clamp_max);
    int clamped = brightness_clamp_hw(hw_val, clamp_min, clamp_max);
    if (!scale_mode) return clamped;
    int span = clamp_max - clamp_min;
    if (span <= 0) return 0;
    int ui = ((clamped - clamp_min) * 100 + (span / 2)) / span;
    if (ui < 0) ui = 0;
    if (ui > 100) ui = 100;
    return ui;
}

int brightness_ui_to_hw(int ui_val, int clamp_min, int clamp_max, bool scale_mode) {
    normalize_clamp_pair(&clamp_min, &clamp_max);
    if (!scale_mode) return brightness_clamp_hw(ui_val, clamp_min, clamp_max);
    if (ui_val < 0) ui_val = 0;
    if (ui_val > 100) ui_val = 100;
    int span = clamp_max - clamp_min;
    if (span <= 0) return clamp_min;
    int hw = clamp_min + (ui_val * span + 50) / 100;
    return brightness_clamp_hw(hw, clamp_min, clamp_max);
}

static void notify_brightness_ui(const char *hardware_id, int brightness) {
    flyout_update_values();
    if (hardware_id && *hardware_id) {
        settings_ui_on_brightness_changed(hardware_id, brightness);
    }
}

static bool set_brightness_from_ui_internal(int direct_idx, const char *hardware_id, int ui_val) {
    ensure_bri_locks();
    bool linked = false;
    bool scale_mode = false;
    if (g_settings) {
        settings_lock();
        linked = g_settings->link_brightness;
        scale_mode = g_settings->scale_clamped_brightness;
        settings_unlock();
    }

    typedef struct {
        char hw_id[128];
        int val;
    } BriUpd;
    BriUpd updated[MAX_APP_MONITORS];
    int updated_count = 0;
    bool found = false;

    char resolved_hw[128] = "";
    const char *target_hw = hardware_id;
    if (direct_idx < 0 && hardware_id && *hardware_id &&
        brightness_resolve_monitor_id(hardware_id, resolved_hw, sizeof(resolved_hw))) {
        target_hw = resolved_hw;
    }

    EnterCriticalSection(&g_cs);
    int target_idx = -1;
    if (direct_idx >= 0) {
        if (direct_idx < g_monitorCount && g_monitors[direct_idx].supports_brightness) {
            target_idx = direct_idx;
        }
    } else if (target_hw && *target_hw) {
        for (int i = 0; i < g_monitorCount; i++) {
            if (!g_monitors[i].supports_brightness) continue;
            if (_stricmp(g_monitors[i].hardware_id, target_hw) == 0 ||
                (g_monitors[i].legacy_id[0] && _stricmp(g_monitors[i].legacy_id, target_hw) == 0)) {
                target_idx = i;
                break;
            }
        }
    }

    if (target_idx >= 0) {
        found = true;
        g_idleDimmed = false;
        g_idleSavedCount = 0;

        int cmin = g_monitors[target_idx].clamp_min;
        int cmax = g_monitors[target_idx].clamp_max;
        int old_hw = g_monitors[target_idx].current_brightness;
        int old_ui = brightness_hw_to_ui(old_hw, cmin, cmax, scale_mode);
        int new_hw = brightness_ui_to_hw(ui_val, cmin, cmax, scale_mode);
        int new_ui = brightness_hw_to_ui(new_hw, cmin, cmax, scale_mode);
        int delta_ui = new_ui - old_ui;

        if (new_hw != old_hw) {
            g_monitors[target_idx].current_brightness = new_hw;
            g_targetBrightness[target_idx] = new_hw;
            g_pendingWrite[target_idx] = true;
        }
        settings_copy_str(updated[updated_count].hw_id, sizeof(updated[updated_count].hw_id),
                          g_monitors[target_idx].hardware_id);
        updated[updated_count].val = new_hw;
        updated_count++;

        if (linked && delta_ui != 0) {
            for (int j = 0; j < g_monitorCount; j++) {
                if (j == target_idx || !g_monitors[j].supports_brightness) continue;
                int jmin = g_monitors[j].clamp_min;
                int jmax = g_monitors[j].clamp_max;
                normalize_clamp_pair(&jmin, &jmax);
                int j_old_ui = brightness_hw_to_ui(g_monitors[j].current_brightness, jmin, jmax, scale_mode);
                int j_min_ui = scale_mode ? 0 : jmin;
                int j_max_ui = scale_mode ? 100 : jmax;
                int j_next_ui = brightness_clamp_hw(j_old_ui + delta_ui, j_min_ui, j_max_ui);
                int j_hw = brightness_ui_to_hw(j_next_ui, jmin, jmax, scale_mode);
                if (j_hw != g_monitors[j].current_brightness) {
                    g_monitors[j].current_brightness = j_hw;
                    g_targetBrightness[j] = j_hw;
                    g_pendingWrite[j] = true;
                    settings_copy_str(updated[updated_count].hw_id, sizeof(updated[updated_count].hw_id),
                                      g_monitors[j].hardware_id);
                    updated[updated_count].val = j_hw;
                    updated_count++;
                }
            }
        }

        for (int u = 0; u < g_monitorCount; u++) {
            if (g_pendingWrite[u]) {
                if (g_hWriteEvent) SetEvent(g_hWriteEvent);
                break;
            }
        }
    }
    LeaveCriticalSection(&g_cs);

    if (found) {
        flyout_update_values();
        if (g_mainHwnd) PostMessageW(g_mainHwnd, WM_APP_SYNC_TIMER, 0, 0);
        for (int u = 0; u < updated_count; u++) {
            settings_ui_on_brightness_changed(updated[u].hw_id, updated[u].val);
        }
    }
    return found;
}

void brightness_set_direct(int index, int brightness) {
    set_brightness_from_ui_internal(index, NULL, brightness);
}

bool brightness_set_by_hardware_id(const char *hardware_id, int brightness) {
    if (!hardware_id || !*hardware_id) return false;
    return set_brightness_from_ui_internal(-1, hardware_id, brightness);
}

static void queue_extra_continuous(bool *pending, bool *is_set, int *pending_val, int action, int value) {
    if (action == SHORTCUT_SET_TO) {
        int clamped = value;
        if (clamped < 0) clamped = 0;
        if (clamped > 100) clamped = 100;
        *is_set = true;
        *pending_val = clamped;
        *pending = true;
    } else {
        int delta = (action == SHORTCUT_DECREASE) ? -value : value;
        if (*pending) {
            *pending_val += delta;
            if (*is_set) {
                if (*pending_val < 0) *pending_val = 0;
                if (*pending_val > 100) *pending_val = 100;
            } else {
                if (*pending_val < -100) *pending_val = -100;
                if (*pending_val > 100) *pending_val = 100;
            }
        } else {
            *is_set = false;
            if (delta < -100) delta = -100;
            if (delta > 100) delta = 100;
            *pending_val = delta;
            *pending = true;
        }
    }
}

void brightness_adjust_feature(const char *target_id, int feature, int action, int value) {
    ensure_bri_locks();
    if (feature == DDC_FEATURE_BRIGHTNESS && brightness_is_idle_dimmed()) {
        brightness_idle_restore();
    }

    bool linked = false;
    bool scale_mode = false;
    if (g_settings) {
        settings_lock();
        linked = g_settings->link_brightness;
        scale_mode = g_settings->scale_clamped_brightness;
        settings_unlock();
    }

    typedef struct {
        char hw_id[128];
        int val;
    } AdjEvent;
    AdjEvent updated[MAX_APP_MONITORS];
    int updated_count = 0;
    bool queued_any = false;
    int single_idx = -1;
    int single_delta_ui = 0;

    char resolved_target[128] = "";
    const char *target_hw = target_id;
    if (target_id && *target_id && _stricmp(target_id, "ALL") != 0 &&
        _stricmp(target_id, "PRIMARY") != 0 &&
        brightness_resolve_monitor_id(target_id, resolved_target, sizeof(resolved_target))) {
        target_hw = resolved_target;
    }

    EnterCriticalSection(&g_cs);
    bool match_all = (!target_id || !*target_id || _stricmp(target_id, "ALL") == 0);

    for (int i = 0; i < g_monitorCount; i++) {
        if (!g_monitors[i].supports_brightness) continue;
        if (match_all ||
            _stricmp(g_monitors[i].hardware_id, target_hw) == 0 ||
            (g_monitors[i].legacy_id[0] && _stricmp(g_monitors[i].legacy_id, target_hw) == 0)) {

            if (feature == DDC_FEATURE_BRIGHTNESS) {
                int cmin = g_monitors[i].clamp_min;
                int cmax = g_monitors[i].clamp_max;
                normalize_clamp_pair(&cmin, &cmax);
                int cur = g_monitors[i].current_brightness;
                int old_ui = brightness_hw_to_ui(cur, cmin, cmax, scale_mode);
                int next;
                if (scale_mode) {
                    int next_ui = ddc_compute_next_value(old_ui, action, value, 0, 100);
                    next = brightness_ui_to_hw(next_ui, cmin, cmax, true);
                } else {
                    next = ddc_compute_next_value(cur, action, value, cmin, cmax);
                }
                int new_ui = brightness_hw_to_ui(next, cmin, cmax, scale_mode);
                daemon_log("brightness_adjust: mon[%d] '%ls' %d -> %d", i, g_monitors[i].display_name, cur, next);
                g_monitors[i].current_brightness = next;
                g_targetBrightness[i] = next;
                g_pendingWrite[i] = true;

                settings_copy_str(updated[updated_count].hw_id, sizeof(updated[updated_count].hw_id), g_monitors[i].hardware_id);
                updated[updated_count].val = next;
                updated_count++;
                queued_any = true;
                single_idx = i;
                single_delta_ui = new_ui - old_ui;
            } else if (!g_monitors[i].is_internal && g_monitors[i].has_physical_handle) {
                if (feature == DDC_FEATURE_CONTRAST) {
                    queue_extra_continuous(&g_extra[i].pending_contrast,
                                           &g_extra[i].contrast_is_set,
                                           &g_extra[i].pending_contrast_val,
                                           action, value);
                    queued_any = true;
                    daemon_log("brightness_adjust_feature: mon[%d] Contrast queued action=%d val=%d", i, action, value);
                } else if (feature == DDC_FEATURE_VOLUME) {
                    queue_extra_continuous(&g_extra[i].pending_volume,
                                           &g_extra[i].volume_is_set,
                                           &g_extra[i].pending_volume_val,
                                           action, value);
                    queued_any = true;
                    daemon_log("brightness_adjust_feature: mon[%d] Volume queued action=%d val=%d", i, action, value);
                } else if (feature == DDC_FEATURE_POWER_MODE) {
                    g_extra[i].pending_power = true;
                    g_extra[i].pending_power_action = action;
                    g_extra[i].pending_power_val = (value >= 1 && value <= 5) ? value : 4;
                    queued_any = true;
                    daemon_log("brightness_adjust_feature: mon[%d] PowerMode queued action=%d val=%d", i, action, value);
                } else if (feature == DDC_FEATURE_INPUT_SOURCE) {
                    g_extra[i].pending_input = true;
                    g_extra[i].pending_input_val = (value >= 1 && value <= 255) ? value : 0x0F;
                    queued_any = true;
                    daemon_log("brightness_adjust_feature: mon[%d] InputSource queued val=0x%02X", i, g_extra[i].pending_input_val);
                }
            }
        }
    }

    if (feature == DDC_FEATURE_BRIGHTNESS && !match_all && linked && single_idx >= 0 && single_delta_ui != 0) {
        for (int j = 0; j < g_monitorCount; j++) {
            if (j == single_idx || !g_monitors[j].supports_brightness) continue;
            int jmin = g_monitors[j].clamp_min;
            int jmax = g_monitors[j].clamp_max;
            normalize_clamp_pair(&jmin, &jmax);
            int j_old_ui = brightness_hw_to_ui(g_monitors[j].current_brightness, jmin, jmax, scale_mode);
            int j_min_ui = scale_mode ? 0 : jmin;
            int j_max_ui = scale_mode ? 100 : jmax;
            int j_next_ui = brightness_clamp_hw(j_old_ui + single_delta_ui, j_min_ui, j_max_ui);
            int j_hw = brightness_ui_to_hw(j_next_ui, jmin, jmax, scale_mode);
            if (j_hw != g_monitors[j].current_brightness) {
                g_monitors[j].current_brightness = j_hw;
                g_targetBrightness[j] = j_hw;
                g_pendingWrite[j] = true;
                settings_copy_str(updated[updated_count].hw_id, sizeof(updated[updated_count].hw_id), g_monitors[j].hardware_id);
                updated[updated_count].val = j_hw;
                updated_count++;
            }
        }
    }

    if (!queued_any) {
        daemon_log("brightness_adjust_feature: NO compatible monitor matched feature=%d target_id='%s' (count=%d)",
                   feature, target_id ? target_id : "(null)", g_monitorCount);
    } else if (g_hWriteEvent) {
        SetEvent(g_hWriteEvent);
    }
    LeaveCriticalSection(&g_cs);

    if (updated_count > 0) {
        flyout_update_values();
        if (g_mainHwnd) PostMessageW(g_mainHwnd, WM_APP_SYNC_TIMER, 0, 0);
        for (int u = 0; u < updated_count; u++) {
            settings_ui_on_brightness_changed(updated[u].hw_id, updated[u].val);
        }
    }
}

void brightness_adjust(const char *target_id, int action, int value) {
    brightness_adjust_feature(target_id, DDC_FEATURE_BRIGHTNESS, action, value);
}

static int compare_known_views(const void *a, const void *b) {
    const KnownMonitorView *va = (const KnownMonitorView *)a;
    const KnownMonitorView *vb = (const KnownMonitorView *)b;
    if (va->is_connected != vb->is_connected) {
        return vb->is_connected ? 1 : -1;
    }
    FILETIME fa, fb;
    if (settings_parse_iso_to_filetime_utc(va->last_seen, &fa) &&
        settings_parse_iso_to_filetime_utc(vb->last_seen, &fb)) {
        LONG cmp = CompareFileTime(&fb, &fa);
        if (cmp != 0) return (int)cmp;
    }
    return strcmp(vb->last_seen, va->last_seen);
}

int brightness_get_known_monitors(KnownMonitorView *out_list, int max_count) {
    if (!out_list || max_count <= 0) return 0;
    ensure_bri_locks();

    MonitorInfo *live = (MonitorInfo *)calloc(MAX_APP_MONITORS, sizeof(MonitorInfo));
    if (!live) return 0;
    int live_count = 0;
    EnterCriticalSection(&g_cs);
    live_count = g_monitorCount;
    if (live_count > MAX_APP_MONITORS) live_count = MAX_APP_MONITORS;
    memcpy(live, g_monitors, sizeof(MonitorInfo) * (size_t)live_count);
    LeaveCriticalSection(&g_cs);

    int out_count = 0;
    bool live_matched[MAX_APP_MONITORS];
    memset(live_matched, 0, sizeof(live_matched));
    if (g_settings) {
        settings_lock();
        int known_count = g_settings->known_monitor_count;
        if (known_count > MAX_KNOWN_MONITORS) known_count = MAX_KNOWN_MONITORS;

        bool known_used[MAX_KNOWN_MONITORS];
        memset(known_used, 0, sizeof(known_used));

        for (int k = 0; k < known_count && out_count < max_count; k++) {
            const KnownMonitorEntry *km = &g_settings->known_monitors[k];
            KnownMonitorView *v = &out_list[out_count];
            memset(v, 0, sizeof(KnownMonitorView));

            settings_copy_str(v->hardware_id, sizeof(v->hardware_id), km->hardware_id);
            settings_copy_str(v->legacy_id, sizeof(v->legacy_id), km->legacy_id);
            utf8_to_wide(km->device_name, v->device_name, 256);
            utf8_to_wide(km->system_model_name, v->system_model_name, 128);
            utf8_to_wide(km->nickname, v->nickname, 64);
            v->is_internal = km->is_internal;
            settings_copy_str(v->last_seen, sizeof(v->last_seen), km->last_seen);
            v->custom_diagonal_inches = km->custom_diagonal_inches;
            int cmin = km->clamp_min;
            int cmax = km->clamp_max;
            normalize_clamp_pair(&cmin, &cmax);
            v->clamp_min = cmin;
            v->clamp_max = cmax;

            if (v->nickname[0]) {
                wcsncpy(v->display_name, v->nickname, 127);
            } else {
                wcsncpy(v->display_name, v->system_model_name, 127);
            }
            out_count++;
        }

        /* Match live monitors to saved entries with the same reconnect rules as
           sync_detected_monitors_with_settings(). This keeps a reconnected
           monitor on its saved row instead of adding it again as a new display. */
        for (int m = 0; m < live_count; m++) {
            int match = brightness_find_known_monitor_match(
                g_settings->known_monitors, known_count, known_used,
                live[m].hardware_id, live[m].legacy_id, live[m].is_internal);
            if (match < 0) continue;
            known_used[match] = true;
            live_matched[m] = true;
            if (match >= out_count) continue;
            KnownMonitorView *v = &out_list[match];
            v->is_connected = true;
            v->supports_brightness = live[m].supports_brightness;
            v->current_brightness = live[m].current_brightness;
            v->auto_diagonal_inches = live[m].auto_diagonal_inches;
        }
        settings_unlock();
    }

    /* Fallback for live monitors that have no saved entry yet */
    for (int m = 0; m < live_count && out_count < max_count; m++) {
        if (live_matched[m]) continue;
        KnownMonitorView *v = &out_list[out_count++];
        memset(v, 0, sizeof(KnownMonitorView));
        settings_copy_str(v->hardware_id, sizeof(v->hardware_id), live[m].hardware_id);
        settings_copy_str(v->legacy_id, sizeof(v->legacy_id), live[m].legacy_id);
        wcsncpy(v->device_name, live[m].device_name, 255);
        wcsncpy(v->system_model_name, live[m].model_name, 127);
        wcsncpy(v->nickname, live[m].nickname, 63);
        wcsncpy(v->display_name, live[m].display_name, 127);
        v->is_internal = live[m].is_internal;
        v->is_connected = true;
        v->supports_brightness = live[m].supports_brightness;
        v->current_brightness = live[m].current_brightness;
        v->clamp_min = live[m].clamp_min;
        v->clamp_max = live[m].clamp_max;
        normalize_clamp_pair(&v->clamp_min, &v->clamp_max);
        v->auto_diagonal_inches = live[m].auto_diagonal_inches;
    }

    if (out_count > 1) {
        qsort(out_list, (size_t)out_count, sizeof(KnownMonitorView), compare_known_views);
    }
    free(live);
    return out_count;
}

bool brightness_set_nickname(const char *hardware_id, const wchar_t *nickname) {
    if (!hardware_id || !*hardware_id || !g_settings) return false;
    ensure_bri_locks();

    /* Trim whitespace copy */
    wchar_t trimmed[64];
    wcsncpy(trimmed, nickname ? nickname : L"", 63);
    trimmed[63] = L'\0';
    wchar_t *start = trimmed;
    while (*start == L' ' || *start == L'\t') start++;
    size_t len = wcslen(start);
    while (len > 0 && (start[len - 1] == L' ' || start[len - 1] == L'\t')) start[--len] = L'\0';

    char nick_utf8[64];
    wide_to_utf8(start, nick_utf8, sizeof(nick_utf8));

    bool changed = false;
    settings_lock();
    for (int k = 0; k < g_settings->known_monitor_count; k++) {
        if (_stricmp(g_settings->known_monitors[k].hardware_id, hardware_id) == 0) {
            KnownMonitorEntry *km = &g_settings->known_monitors[k];
            if (strcmp(km->nickname, nick_utf8) != 0) {
                settings_copy_str(km->nickname, sizeof(km->nickname), nick_utf8);
                settings_copy_str(km->display_name, sizeof(km->display_name),
                                  km->nickname[0] ? km->nickname : km->system_model_name);
                changed = true;
            }
            break;
        }
    }
    settings_unlock();

    wchar_t canon[64];
    utf8_to_wide(nick_utf8, canon, 64);

    EnterCriticalSection(&g_cs);
    for (int m = 0; m < g_monitorCount; m++) {
        if (_stricmp(g_monitors[m].hardware_id, hardware_id) == 0) {
            wcsncpy(g_monitors[m].nickname, canon, 63);
            g_monitors[m].nickname[63] = L'\0';
            wcsncpy(g_monitors[m].display_name,
                    canon[0] ? canon : g_monitors[m].model_name, 127);
            g_monitors[m].display_name[127] = L'\0';
            break;
        }
    }
    LeaveCriticalSection(&g_cs);

    return changed;
}

bool brightness_forget_monitor(const char *hardware_id) {
    if (!hardware_id || !*hardware_id || !g_settings) return false;

    bool removed = false;

    settings_lock();
    for (int k = 0; k < g_settings->known_monitor_count; k++) {
        const KnownMonitorEntry *km = &g_settings->known_monitors[k];
        bool km_stable = (_strnicmp(km->hardware_id, "MON_", 4) == 0 ||
                          _strnicmp(km->hardware_id, "WMI_", 4) == 0);
        if (_stricmp(km->hardware_id, hardware_id) == 0 ||
            (!km_stable && km->legacy_id[0] &&
             _stricmp(km->legacy_id, hardware_id) == 0)) {
            memmove(&g_settings->known_monitors[k],
                    &g_settings->known_monitors[k + 1],
                    sizeof(KnownMonitorEntry) * (size_t)(g_settings->known_monitor_count - k - 1));
            g_settings->known_monitor_count--;
            removed = true;
            break;
        }
    }
    settings_unlock();

    if (removed) {
        settings_save_locked(g_settings);
    }
    return removed;
}

bool brightness_set_custom_diagonal(const char *hardware_id, double custom_inches) {
    if (!hardware_id || !*hardware_id || !g_settings) return false;
    if (!isfinite(custom_inches) || custom_inches < 1.0) custom_inches = 0.0;
    if (custom_inches > 200.0) custom_inches = 200.0;

    bool changed = false;
    settings_lock();
    for (int k = 0; k < g_settings->known_monitor_count; k++) {
        KnownMonitorEntry *km = &g_settings->known_monitors[k];
        if (_stricmp(km->hardware_id, hardware_id) == 0) {
            if (fabs(km->custom_diagonal_inches - custom_inches) > 0.01) {
                km->custom_diagonal_inches = custom_inches;
                changed = true;
            }
            break;
        }
    }
    settings_unlock();
    return changed;
}

double brightness_find_custom_diagonal_for_ids(const AppSettings *settings,
                                             const char *hw_id, const char *legacy_id, const char *edid_model) {
    if (!settings) return 0.0;

    /* 1. Exact hardware_id match (handles MON_..., WMI_..., or legacy PHY_...) */
    if (hw_id && hw_id[0]) {
        for (int k = 0; k < settings->known_monitor_count; k++) {
            const KnownMonitorEntry *km = &settings->known_monitors[k];
            if (km->hardware_id[0] && _stricmp(km->hardware_id, hw_id) == 0) {
                return km->custom_diagonal_inches;
            }
        }
    }

    /* 2. Internal panel match by extracted EDID model when caller resolved device before WMI ID */
    if (edid_model && edid_model[0]) {
        for (int k = 0; k < settings->known_monitor_count; k++) {
            const KnownMonitorEntry *km = &settings->known_monitors[k];
            if (!km->is_internal) continue;
            char km_edid[32];
            extract_edid_model_a(km->device_name, km_edid, sizeof(km_edid));
            if (km_edid[0] && _stricmp(km_edid, edid_model) == 0) {
                return km->custom_diagonal_inches;
            }
        }
    }

    /* 3. Legacy port fallback only for saved entries lacking a stable MON_/WMI_ ID */
    if (legacy_id && legacy_id[0]) {
        for (int k = 0; k < settings->known_monitor_count; k++) {
            const KnownMonitorEntry *km = &settings->known_monitors[k];
            bool km_stable = (_strnicmp(km->hardware_id, "MON_", 4) == 0 ||
                              _strnicmp(km->hardware_id, "WMI_", 4) == 0);
            if (!km_stable &&
                (_stricmp(km->hardware_id, legacy_id) == 0 ||
                 (km->legacy_id[0] && _stricmp(km->legacy_id, legacy_id) == 0))) {
                return km->custom_diagonal_inches;
            }
        }
    }
    return 0.0;
}

double brightness_get_custom_diagonal_for_device(const wchar_t *display_device) {
    if (!display_device || !*display_device || !g_settings) return 0.0;
    ensure_bri_locks();

    char hw_id[128] = "";
    char legacy_id[128] = "";
    char edid_model[32] = "";

    /* Fast path: reuse cached live monitor mapping populated during refresh */
    EnterCriticalSection(&g_cs);
    for (int i = 0; i < g_monitorCount; i++) {
        if (g_monitors[i].desktop_device[0] &&
            _wcsicmp(g_monitors[i].desktop_device, display_device) == 0) {
            settings_copy_str(hw_id, sizeof(hw_id), g_monitors[i].hardware_id);
            settings_copy_str(legacy_id, sizeof(legacy_id), g_monitors[i].legacy_id);
            break;
        }
    }
    LeaveCriticalSection(&g_cs);

    if (!hw_id[0]) {
        DISPLAY_DEVICEW dd;
        wchar_t stable_id[256] = L"";
        if (get_nth_active_monitor_device(display_device, 0, &dd)) {
            wcsncpy(stable_id, dd.DeviceID, 255);
            extract_edid_model_w(stable_id, edid_model, sizeof(edid_model));
        }
        char san_stable[120];
        sanitize_id_w(stable_id, san_stable, sizeof(san_stable));
        char san_dev[64];
        sanitize_id_w(display_device, san_dev, sizeof(san_dev));
        if (san_stable[0]) {
            snprintf(hw_id, sizeof(hw_id), "MON_%s", san_stable);
        } else if (san_dev[0]) {
            snprintf(hw_id, sizeof(hw_id), "PHY_%s_0", san_dev);
        }
        if (san_dev[0]) {
            snprintf(legacy_id, sizeof(legacy_id), "PHY_%s_0", san_dev);
        }
    }

    settings_lock();
    double custom = brightness_find_custom_diagonal_for_ids(g_settings, hw_id, legacy_id, edid_model);
    settings_unlock();
    return custom;
}

bool brightness_set_clamp_bounds(const char *hardware_id, int clamp_min, int clamp_max) {
    if (!hardware_id || !*hardware_id || !g_settings) return false;
    ensure_bri_locks();
    normalize_clamp_pair(&clamp_min, &clamp_max);

    bool changed = false;
    settings_lock();
    for (int k = 0; k < g_settings->known_monitor_count; k++) {
        KnownMonitorEntry *km = &g_settings->known_monitors[k];
        if (_stricmp(km->hardware_id, hardware_id) == 0) {
            if (km->clamp_min != clamp_min || km->clamp_max != clamp_max) {
                km->clamp_min = clamp_min;
                km->clamp_max = clamp_max;
                changed = true;
            }
            break;
        }
    }
    settings_unlock();

    bool updated_live = false;
    char matched_id[128] = "";
    int clamped_bri = 0;
    char resolved_hw[128] = "";
    const char *live_hw = hardware_id;
    if (brightness_resolve_monitor_id(hardware_id, resolved_hw, sizeof(resolved_hw))) {
        live_hw = resolved_hw;
    }
    EnterCriticalSection(&g_cs);
    for (int m = 0; m < g_monitorCount; m++) {
        if (_stricmp(g_monitors[m].hardware_id, live_hw) == 0) {
            g_monitors[m].clamp_min = clamp_min;
            g_monitors[m].clamp_max = clamp_max;
            if (g_monitors[m].supports_brightness) {
                int clamped = brightness_clamp_hw(g_monitors[m].current_brightness, clamp_min, clamp_max);
                if (clamped != g_monitors[m].current_brightness) {
                    g_monitors[m].current_brightness = clamped;
                    g_targetBrightness[m] = clamped;
                    g_pendingWrite[m] = true;
                    if (g_hWriteEvent) SetEvent(g_hWriteEvent);
                    settings_copy_str(matched_id, sizeof(matched_id), g_monitors[m].hardware_id);
                    clamped_bri = clamped;
                    updated_live = true;
                }
            }
            break;
        }
    }
    LeaveCriticalSection(&g_cs);

    if (updated_live) {
        notify_brightness_ui(matched_id, clamped_bri);
    }
    return changed;
}

bool brightness_is_idle_dimmed(void) {
    ensure_bri_locks();
    EnterCriticalSection(&g_cs);
    bool dimmed = g_idleDimmed;
    LeaveCriticalSection(&g_cs);
    return dimmed;
}

void brightness_idle_dim(int dim_level) {
    ensure_bri_locks();
    typedef struct { char hw_id[128]; int val; } Upd;
    Upd updated[MAX_APP_MONITORS];
    int updated_count = 0;
    bool queued = false;

    EnterCriticalSection(&g_cs);
    if (!g_idleDimmed) {
        g_idleSavedCount = 0;
        for (int i = 0; i < g_monitorCount; i++) {
            if (!g_monitors[i].supports_brightness) continue;
            if (g_idleSavedCount < MAX_APP_MONITORS) {
                settings_copy_str(g_idleSavedIds[g_idleSavedCount],
                                  sizeof(g_idleSavedIds[0]),
                                  g_monitors[i].hardware_id);
                g_idleSavedBri[g_idleSavedCount] = g_monitors[i].current_brightness;
                g_idleSavedCount++;
            }
            int target = brightness_clamp_hw(dim_level, g_monitors[i].clamp_min, g_monitors[i].clamp_max);
            if (target < g_monitors[i].current_brightness) {
                g_monitors[i].current_brightness = target;
                g_targetBrightness[i] = target;
                g_pendingWrite[i] = true;
                queued = true;
                settings_copy_str(updated[updated_count].hw_id, sizeof(updated[0].hw_id), g_monitors[i].hardware_id);
                updated[updated_count].val = target;
                updated_count++;
            }
        }
        g_idleDimmed = true;
        if (queued && g_hWriteEvent) SetEvent(g_hWriteEvent);
    }
    LeaveCriticalSection(&g_cs);

    if (updated_count > 0) {
        flyout_update_values();
        if (g_mainHwnd) PostMessageW(g_mainHwnd, WM_APP_SYNC_TIMER, 0, 0);
        for (int u = 0; u < updated_count; u++) {
            settings_ui_on_brightness_changed(updated[u].hw_id, updated[u].val);
        }
    }
}

void brightness_idle_restore(void) {
    ensure_bri_locks();
    typedef struct { char hw_id[128]; int val; } Upd;
    Upd updated[MAX_APP_MONITORS];
    int updated_count = 0;
    bool queued = false;

    EnterCriticalSection(&g_cs);
    if (g_idleDimmed) {
        for (int i = 0; i < g_monitorCount; i++) {
            if (!g_monitors[i].supports_brightness) continue;
            for (int k = 0; k < g_idleSavedCount; k++) {
                if (_stricmp(g_monitors[i].hardware_id, g_idleSavedIds[k]) == 0) {
                    int target = brightness_clamp_hw(g_idleSavedBri[k],
                                                     g_monitors[i].clamp_min,
                                                     g_monitors[i].clamp_max);
                    if (target != g_monitors[i].current_brightness) {
                        g_monitors[i].current_brightness = target;
                        g_targetBrightness[i] = target;
                        g_pendingWrite[i] = true;
                        queued = true;
                        settings_copy_str(updated[updated_count].hw_id, sizeof(updated[0].hw_id),
                                          g_monitors[i].hardware_id);
                        updated[updated_count].val = target;
                        updated_count++;
                    }
                    break;
                }
            }
        }
        g_idleDimmed = false;
        g_idleSavedCount = 0;
        if (queued && g_hWriteEvent) SetEvent(g_hWriteEvent);
    }
    LeaveCriticalSection(&g_cs);

    if (updated_count > 0) {
        flyout_update_values();
        if (g_mainHwnd) PostMessageW(g_mainHwnd, WM_APP_SYNC_TIMER, 0, 0);
        for (int u = 0; u < updated_count; u++) {
            settings_ui_on_brightness_changed(updated[u].hw_id, updated[u].val);
        }
    }
}

void brightness_apply_schedule_target(const char *target_id, int brightness_pct) {
    ensure_bri_locks();
    typedef struct { char hw_id[128]; int val; } Upd;
    Upd updated[MAX_APP_MONITORS];
    int updated_count = 0;
    bool queued = false;

    char resolved_target[128] = "";
    const char *target_hw = target_id;
    if (target_id && *target_id && _stricmp(target_id, "ALL") != 0 &&
        _stricmp(target_id, "PRIMARY") != 0 &&
        brightness_resolve_monitor_id(target_id, resolved_target, sizeof(resolved_target))) {
        target_hw = resolved_target;
    }

    EnterCriticalSection(&g_cs);
    bool match_all = (!target_id || !*target_id || _stricmp(target_id, "ALL") == 0);
    for (int i = 0; i < g_monitorCount; i++) {
        if (!g_monitors[i].supports_brightness) continue;
        if (match_all ||
            _stricmp(g_monitors[i].hardware_id, target_hw) == 0 ||
            (g_monitors[i].legacy_id[0] && _stricmp(g_monitors[i].legacy_id, target_hw) == 0)) {
            int target = brightness_clamp_hw(brightness_pct, g_monitors[i].clamp_min, g_monitors[i].clamp_max);
            if (g_idleDimmed) {
                for (int k = 0; k < g_idleSavedCount; k++) {
                    if (_stricmp(g_monitors[i].hardware_id, g_idleSavedIds[k]) == 0) {
                        g_idleSavedBri[k] = target;
                        break;
                    }
                }
            } else if (target != g_monitors[i].current_brightness) {
                g_monitors[i].current_brightness = target;
                g_targetBrightness[i] = target;
                g_pendingWrite[i] = true;
                queued = true;
                settings_copy_str(updated[updated_count].hw_id, sizeof(updated[0].hw_id), g_monitors[i].hardware_id);
                updated[updated_count].val = target;
                updated_count++;
            }
        }
    }
    if (queued && g_hWriteEvent) SetEvent(g_hWriteEvent);
    LeaveCriticalSection(&g_cs);

    if (updated_count > 0) {
        flyout_update_values();
        if (g_mainHwnd) PostMessageW(g_mainHwnd, WM_APP_SYNC_TIMER, 0, 0);
        for (int u = 0; u < updated_count; u++) {
            settings_ui_on_brightness_changed(updated[u].hw_id, updated[u].val);
        }
    }
}

static long sched_civil_to_days(int y, int m, int d) {
    y -= (m <= 2);
    int era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153U * (unsigned)(m + (m > 2 ? -3 : 9)) + 2U) / 5U + (unsigned)d - 1U;
    unsigned doe = yoe * 365U + yoe / 4U - yoe / 100U + doy;
    return (long)(era * 146097 + (int)doe - 719468);
}

int brightness_collect_matching_schedules(const AppSettings *settings,
                                          int prev_year, int prev_month, int prev_day, int prev_min,
                                          int cur_year, int cur_month, int cur_day, int cur_min,
                                          int *out_indices, int max_out) {
    if (!settings || !settings->schedules_enabled || !out_indices || max_out <= 0) return 0;
    long delta_days = sched_civil_to_days(cur_year, cur_month, cur_day) -
                      sched_civil_to_days(prev_year, prev_month, prev_day);
    long delta_mins = delta_days * 1440L + (long)(cur_min - prev_min);
    if (delta_mins <= 0) return 0;

    int count = 0;
    long win = (delta_mins > 2L) ? 0L : (delta_mins - 1L);
    for (long back = win; back >= 0 && count < max_out; back--) {
        int target_min = cur_min - (int)back;
        while (target_min < 0) target_min += 1440;
        target_min %= 1440;
        for (int i = 0; i < settings->schedule_count && i < MAX_SCHEDULE_RULES && count < max_out; i++) {
            const BrightnessScheduleRule *sr = &settings->schedules[i];
            if (!sr->enabled) continue;
            int rmin = sr->hour * 60 + sr->minute;
            if (rmin == target_min) {
                out_indices[count++] = i;
            }
        }
    }
    return count;
}

static int solar_day_of_year(int y, int m, int d) {
    static const int mdays[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    bool leap = ((y % 4 == 0 && y % 100 != 0) || (y % 400 == 0));
    int doy = d;
    for (int i = 0; i < m - 1 && i < 12; i++) {
        doy += mdays[i];
        if (i == 1 && leap) doy += 1;
    }
    return doy;
}

bool solar_calc_sunrise_sunset(int year, int month, int day,
                               double lat_deg, double lon_deg,
                               int tz_offset_min,
                               int *out_sunrise_min, int *out_sunset_min) {
    if (!out_sunrise_min || !out_sunset_min) return false;
    if (!isfinite(lat_deg) || !isfinite(lon_deg)) return false;
    if (lat_deg < -89.9) lat_deg = -89.9;
    if (lat_deg > 89.9) lat_deg = 89.9;
    if (lon_deg < -180.0 || lon_deg > 180.0) return false;

    const double PI = 3.14159265358979323846;
    const double DEG2RAD = PI / 180.0;
    const double RAD2DEG = 180.0 / PI;
    const double zenith = 90.833; /* Official sunrise/sunset including atmospheric refraction */

    int doy = solar_day_of_year(year, month, day);
    double gamma = (2.0 * PI / 365.0) * (double)(doy - 1);

    /* Equation of time (minutes) and solar declination (radians) */
    double eqtime = 229.18 * (0.000075
                              + 0.001868 * cos(gamma)
                              - 0.032077 * sin(gamma)
                              - 0.014615 * cos(2.0 * gamma)
                              - 0.040849 * sin(2.0 * gamma));
    double decl = 0.006918
                  - 0.399912 * cos(gamma)
                  + 0.070257 * sin(gamma)
                  - 0.006758 * cos(2.0 * gamma)
                  + 0.000907 * sin(2.0 * gamma)
                  - 0.002697 * cos(3.0 * gamma)
                  + 0.001480 * sin(3.0 * gamma);

    double lat_rad = lat_deg * DEG2RAD;
    double cos_ha = (cos(zenith * DEG2RAD) / (cos(lat_rad) * cos(decl))) - (tan(lat_rad) * tan(decl));
    if (cos_ha > 1.0 || cos_ha < -1.0) {
        return false; /* Polar night or midnight sun */
    }

    double ha_deg = acos(cos_ha) * RAD2DEG;
    double sunrise_utc = 720.0 - 4.0 * (lon_deg + ha_deg) - eqtime;
    double sunset_utc  = 720.0 - 4.0 * (lon_deg - ha_deg) - eqtime;

    int sr = (int)lround(sunrise_utc + (double)tz_offset_min);
    int ss = (int)lround(sunset_utc  + (double)tz_offset_min);
    while (sr < 0) sr += 1440;
    while (sr >= 1440) sr -= 1440;
    while (ss < 0) ss += 1440;
    while (ss >= 1440) ss -= 1440;

    *out_sunrise_min = sr;
    *out_sunset_min = ss;
    return true;
}

double solar_compute_night_factor(int cur_min, int sunrise_min, int sunset_min, int transition_min) {
    if (transition_min < 0) transition_min = 0;
    while (cur_min < 0) cur_min += 1440;
    cur_min %= 1440;

    int day_start = sunrise_min;
    int day_full = sunrise_min + transition_min;
    int night_start = sunset_min;
    int night_full = sunset_min + transition_min;

    if (cur_min >= day_full && cur_min < night_start) {
        return 0.0; /* Full day */
    }
    if (transition_min > 0 && cur_min >= night_start && cur_min < night_full) {
        return (double)(cur_min - night_start) / (double)transition_min;
    }
    if (transition_min > 0 && cur_min >= day_start && cur_min < day_full) {
        return 1.0 - ((double)(cur_min - day_start) / (double)transition_min);
    }
    return 1.0; /* Full night */
}
