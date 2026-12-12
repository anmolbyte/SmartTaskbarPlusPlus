#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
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
#include "brightness.h"
#include "resource.h"

void flyout_update_values(void);
void settings_ui_on_brightness_changed(const char *hardware_id, int brightness);
void daemon_log(const char *fmt, ...);

static HWND g_mainHwnd = NULL;
static AppSettings *g_settings = NULL;

static MonitorInfo g_monitors[MAX_APP_MONITORS];
static int g_monitorCount = 0;
static int g_targetBrightness[MAX_APP_MONITORS];
static bool g_pendingWrite[MAX_APP_MONITORS];
static volatile LONG g_monitorGeneration = 0;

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
} DdcExtraState;

static DdcExtraState g_extra[MAX_APP_MONITORS];

static PHYSICAL_MONITOR g_allocatedPhys[MAX_APP_MONITORS * 4];
static DWORD g_allocatedPhysCount = 0;

static HANDLE g_hWorkerThread = NULL;
static HANDLE g_hWriteEvent = NULL;
static volatile LONG g_workerStop = 0;

static CRITICAL_SECTION g_cs;       /* Protects g_monitors, g_monitorCount, targets, pending flags */
static CRITICAL_SECTION g_physLock; /* Protects g_allocatedPhys & active DDC/CI / WMI hardware calls */
static INIT_ONCE g_briLocksOnce = INIT_ONCE_STATIC_INIT;

static BOOL CALLBACK init_bri_locks_cb(PINIT_ONCE InitOnce, PVOID Parameter, PVOID *lpContext) {
    (void)InitOnce; (void)Parameter; (void)lpContext;
    InitializeCriticalSection(&g_cs);
    InitializeCriticalSection(&g_physLock);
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

static int get_active_desktop_edids(char edids[][32], int max_edids) {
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
                        if (_stricmp(edids[k], edid) == 0) {
                            already = true;
                            break;
                        }
                    }
                    if (!already) {
                        size_t elen = strlen(edid);
                        if (elen >= sizeof(edids[count])) elen = sizeof(edids[count]) - 1;
                        memcpy(edids[count], edid, elen);
                        edids[count][elen] = '\0';
                        count++;
                    }
                }
            }
        }
    }
    return count;
}

static int query_wmi_friendly_names(WmiIdEntry *out_entries, int max_entries) {
    int count = 0;
    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    bool need_uninit = (hr == S_OK || hr == S_FALSE);
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) {
        return 0;
    }

    IWbemLocator *pLoc = NULL;
    hr = CoCreateInstance(&CLSID_WbemLocator, 0, CLSCTX_INPROC_SERVER, &IID_IWbemLocator, (LPVOID *)&pLoc);
    if (!SUCCEEDED(hr) || !pLoc) {
        if (need_uninit) CoUninitialize();
        return 0;
    }

    BSTR bstrNamespace = SysAllocString(L"ROOT\\WMI");
    IWbemServices *pSvc = NULL;
    hr = IWbemLocator_ConnectServer(pLoc, bstrNamespace, NULL, NULL, 0, 0, 0, 0, &pSvc);
    SysFreeString(bstrNamespace);

    if (SUCCEEDED(hr) && pSvc) {
        CoSetProxyBlanket((IUnknown *)pSvc, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, NULL,
                          RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, NULL, EOAC_NONE);

        BSTR bstrQuery = SysAllocString(L"SELECT InstanceName, UserFriendlyName FROM WmiMonitorID");
        BSTR bstrWQL = SysAllocString(L"WQL");
        IEnumWbemClassObject *pEnum = NULL;
        hr = IWbemServices_ExecQuery(pSvc, bstrWQL, bstrQuery,
                                     WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, NULL, &pEnum);
        SysFreeString(bstrQuery);
        SysFreeString(bstrWQL);

        if (SUCCEEDED(hr) && pEnum) {
            IWbemClassObject *pObj = NULL;
            ULONG uRet = 0;
            while (count < max_entries &&
                   IEnumWbemClassObject_Next(pEnum, WBEM_INFINITE, 1, &pObj, &uRet) == S_OK && uRet == 1) {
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

                        /* Trim trailing spaces */
                        while (idx > 0 && decoded[idx - 1] == L' ') {
                            decoded[--idx] = L'\0';
                        }

                        if (decoded[0] != L'\0') {
                            memset(&out_entries[count], 0, sizeof(WmiIdEntry));
                            if (vtInst.vt == VT_BSTR && vtInst.bstrVal) {
                                wcsncpy(out_entries[count].instance_name, vtInst.bstrVal, 255);
                            }
                            wcsncpy(out_entries[count].friendly_name, decoded, 127);
                            count++;
                        }
                    }
                }

                VariantClear(&vtInst);
                VariantClear(&vtName);
                IWbemClassObject_Release(pObj);
            }
            IEnumWbemClassObject_Release(pEnum);
        }
        IWbemServices_Release(pSvc);
    }

    IWbemLocator_Release(pLoc);
    if (need_uninit) CoUninitialize();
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

static void detect_wmi_monitors(MonitorInfo *out_mons, int *io_count,
                                const char active_edids[][32], int active_edids_count,
                                const WmiIdEntry *wmi_names, int wmi_names_count) {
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

        BSTR bstrQuery = SysAllocString(L"SELECT * FROM WmiMonitorBrightness");
        BSTR bstrWQL = SysAllocString(L"WQL");
        IEnumWbemClassObject *pEnumerator = NULL;
        hr = IWbemServices_ExecQuery(pSvc, bstrWQL, bstrQuery,
                                     WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, NULL, &pEnumerator);
        SysFreeString(bstrQuery);
        SysFreeString(bstrWQL);

        if (SUCCEEDED(hr) && pEnumerator) {
            IWbemClassObject *pclsObj = NULL;
            ULONG uReturn = 0;

            while (IEnumWbemClassObject_Next(pEnumerator, WBEM_INFINITE, 1, &pclsObj, &uReturn) == S_OK && uReturn == 1) {
                if (*io_count >= MAX_APP_MONITORS) {
                    IWbemClassObject_Release(pclsObj);
                    break;
                }

                VARIANT vtInstance, vtCur;
                VariantInit(&vtInstance);
                VariantInit(&vtCur);

                IWbemClassObject_Get(pclsObj, L"InstanceName", 0, &vtInstance, 0, 0);
                IWbemClassObject_Get(pclsObj, L"CurrentBrightness", 0, &vtCur, 0, 0);

                wchar_t inst[256] = L"InternalDisplay";
                if (vtInstance.vt == VT_BSTR && vtInstance.bstrVal) {
                    wcsncpy(inst, vtInstance.bstrVal, 255);
                    inst[255] = L'\0';
                }

                /* Clamshell suppression: check active desktop EDIDs */
                char edid[32];
                extract_edid_model_w(inst, edid, sizeof(edid));
                bool attached = true;
                if (active_edids_count > 0 && edid[0] != '\0') {
                    attached = false;
                    for (int k = 0; k < active_edids_count; k++) {
                        if (_stricmp(active_edids[k], edid) == 0) {
                            attached = true;
                            break;
                        }
                    }
                }

                if (attached) {
                    MonitorInfo *m = &out_mons[*io_count];
                    memset(m, 0, sizeof(MonitorInfo));
                    m->is_internal = true;
                    wcsncpy(m->wmi_instance_name, inst, 255);
                    wcsncpy(m->device_name, inst, 255);

                    char san[120];
                    sanitize_id_w(inst, san, sizeof(san));
                    snprintf(m->hardware_id, sizeof(m->hardware_id), "WMI_%s", san);
                    settings_copy_str(m->legacy_id, sizeof(m->legacy_id), m->hardware_id);

                    const wchar_t *friendly = match_wmi_friendly_by_edid_or_instance(wmi_names, wmi_names_count, inst);
                    if (friendly && *friendly) {
                        wcsncpy(m->model_name, friendly, 127);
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
                    m->min_brightness = 0;
                    m->max_brightness = 100;
                    m->has_physical_handle = false;
                    m->physical_handle = NULL;
                    m->physical_index = 0;

                    (*io_count)++;
                }

                VariantClear(&vtInstance);
                VariantClear(&vtCur);
                IWbemClassObject_Release(pclsObj);
            }
            IEnumWbemClassObject_Release(pEnumerator);
        }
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
} DetectEnumCtx;

static bool get_nth_active_monitor_device(const wchar_t *adapter_name, DWORD target_idx, DISPLAY_DEVICEW *out_dd) {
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
    out_dd->cb = sizeof(*out_dd);
    return EnumDisplayDevicesW(adapter_name, target_idx, out_dd, 0) != FALSE;
}

static BOOL CALLBACK EnumMonitorsProc(HMONITOR hMon, HDC hdc, LPRECT lpRect, LPARAM lParam) {
    (void)hdc; (void)lpRect;
    DetectEnumCtx *ctx = (DetectEnumCtx *)lParam;
    if (*ctx->io_count >= MAX_APP_MONITORS) return FALSE;

    DWORD physCount = 0;
    if (!GetNumberOfPhysicalMonitorsFromHMONITOR(hMon, &physCount) || physCount == 0) {
        return TRUE;
    }

    PHYSICAL_MONITOR *pPhys = (PHYSICAL_MONITOR *)malloc(sizeof(PHYSICAL_MONITOR) * physCount);
    if (!pPhys) return TRUE;

    if (!GetPhysicalMonitorsFromHMONITOR(hMon, physCount, pPhys)) {
        free(pPhys);
        return TRUE;
    }

    MONITORINFOEXW mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(hMon, (LPMONITORINFO)&mi);

    for (DWORD i = 0; i < physCount; i++) {
        if (*ctx->io_count >= MAX_APP_MONITORS) {
            DestroyPhysicalMonitors(1, &pPhys[i]);
            continue;
        }

        DISPLAY_DEVICEW dd;
        wchar_t stable_id[256] = L"";
        wchar_t model_str[128] = L"";
        if (get_nth_active_monitor_device(mi.szDevice, i, &dd)) {
            wcsncpy(stable_id, dd.DeviceID, 255);
            wcsncpy(model_str, dd.DeviceString, 127);
        }

        /* Deduplication: check if internal display already handled via WMI */
        char edid[32];
        extract_edid_model_w(stable_id, edid, sizeof(edid));
        bool duplicate = false;
        if (edid[0] != '\0') {
            for (int k = 0; k < *ctx->io_count; k++) {
                if (ctx->out_mons[k].is_internal && strstr(ctx->out_mons[k].hardware_id, edid)) {
                    if (model_str[0] && wcsstr(model_str, L"Generic") == NULL) {
                        wcsncpy(ctx->out_mons[k].model_name, model_str, 127);
                        wcsncpy(ctx->out_mons[k].display_name, model_str, 127);
                    }
                    duplicate = true;
                    break;
                }
            }
        }
        if (duplicate) {
            DestroyPhysicalMonitors(1, &pPhys[i]);
            continue;
        }

        if (g_allocatedPhysCount >= sizeof(g_allocatedPhys) / sizeof(g_allocatedPhys[0])) {
            DestroyPhysicalMonitors(1, &pPhys[i]);
            continue;
        }
        g_allocatedPhys[g_allocatedPhysCount++] = pPhys[i];

        MonitorInfo *m = &ctx->out_mons[*ctx->io_count];
        memset(m, 0, sizeof(MonitorInfo));
        m->is_internal = false;
        m->has_physical_handle = true;
        m->physical_handle = pPhys[i].hPhysicalMonitor;
        m->physical_index = (int)i;
        wcsncpy(m->device_name, mi.szDevice, 255);

        char san_stable[120];
        sanitize_id_w(stable_id, san_stable, sizeof(san_stable));
        if (san_stable[0]) {
            snprintf(m->hardware_id, sizeof(m->hardware_id), "MON_%s", san_stable);
        } else {
            char san_dev[64];
            sanitize_id_w(mi.szDevice, san_dev, sizeof(san_dev));
            snprintf(m->hardware_id, sizeof(m->hardware_id), "PHY_%s_%lu", san_dev, i);
        }

        char san_dev[64];
        sanitize_id_w(mi.szDevice, san_dev, sizeof(san_dev));
        snprintf(m->legacy_id, sizeof(m->legacy_id), "PHY_%s_%lu", san_dev, i);

        /* Friendly name resolution: WmiMonitorID -> DXVA2 desc -> PnP string -> Device fallback */
        const wchar_t *wmi_friendly = match_wmi_friendly_by_edid_or_instance(ctx->wmi_names, ctx->wmi_names_count, stable_id);
        if (wmi_friendly && *wmi_friendly) {
            wcsncpy(m->model_name, wmi_friendly, 127);
        } else if (pPhys[i].szPhysicalMonitorDescription[0] &&
                   wcsstr(pPhys[i].szPhysicalMonitorDescription, L"Generic") == NULL) {
            wcsncpy(m->model_name, pPhys[i].szPhysicalMonitorDescription, 127);
        } else if (model_str[0] && wcsstr(model_str, L"Generic") == NULL) {
            wcsncpy(m->model_name, model_str, 127);
        } else {
            swprintf(m->model_name, 128, L"External Monitor %d", *ctx->io_count + 1);
        }
        wcsncpy(m->display_name, m->model_name, 127);

        /* Query initial brightness: VCP 0x10 luminance first, then high level */
        MC_VCP_CODE_TYPE pvct;
        DWORD vcpCur = 0, vcpMax = 0;
        DWORD minB = 0, curB = 50, maxB = 100;
        if (GetVCPFeatureAndVCPFeatureReply(pPhys[i].hPhysicalMonitor, 0x10, &pvct, &vcpCur, &vcpMax) && vcpMax > 0) {
            int val = (int)vcpCur;
            if (vcpMax != 100 && vcpMax > 0) {
                val = (int)((vcpCur * 100ULL) / vcpMax);
            }
            if (val < 0) val = 0;
            if (val > 100) val = 100;
            m->current_brightness = val;
            m->min_brightness = 0;
            m->max_brightness = (int)vcpMax;
        } else if (GetMonitorBrightness(pPhys[i].hPhysicalMonitor, &minB, &curB, &maxB)) {
            int val = (int)curB;
            if (maxB > minB && (maxB != 100 || minB != 0)) {
                val = (int)(((curB - minB) * 100ULL) / (maxB - minB));
            }
            if (val < 0) val = 0;
            if (val > 100) val = 100;
            m->current_brightness = val;
            m->min_brightness = (int)minB;
            m->max_brightness = (int)maxB;
        } else {
            m->current_brightness = 50;
            m->min_brightness = 0;
            m->max_brightness = 100;
        }

        daemon_log("EnumMonitorsProc: slot=%d dev='%ls' model='%ls' pPhys[%lu]=%p cur=%d",
                   *ctx->io_count, mi.szDevice, m->model_name, i, pPhys[i].hPhysicalMonitor, m->current_brightness);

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

static void sync_detected_monitors_with_settings(MonitorInfo *mons, int count) {
    if (!g_settings) return;

    char now_iso[64];
    settings_format_now_utc_iso(now_iso, sizeof(now_iso));
    bool shortcuts_changed = false;
    bool known_changed = false;

    settings_lock();

    for (int i = 0; i < count; i++) {
        MonitorInfo *m = &mons[i];
        int match = -1;
        for (int k = 0; k < g_settings->known_monitor_count; k++) {
            KnownMonitorEntry *km = &g_settings->known_monitors[k];
            if (_stricmp(km->hardware_id, m->hardware_id) == 0 ||
                (km->is_internal == m->is_internal && m->legacy_id[0] &&
                 (_stricmp(km->hardware_id, m->legacy_id) == 0 ||
                  (km->legacy_id[0] && _stricmp(km->legacy_id, m->legacy_id) == 0)))) {
                match = k;
                break;
            }
        }

        if (match >= 0) {
            KnownMonitorEntry *km = &g_settings->known_monitors[match];

            /* Upgrade legacy PHY_ target IDs in shortcuts */
            if (!m->is_internal && strcmp(km->hardware_id, m->hardware_id) != 0) {
                for (int s = 0; s < g_settings->shortcut_count; s++) {
                    if (_stricmp(g_settings->shortcuts[s].target_monitor_id, km->hardware_id) == 0) {
                        strncpy(g_settings->shortcuts[s].target_monitor_id, m->hardware_id,
                                sizeof(g_settings->shortcuts[s].target_monitor_id) - 1);
                        shortcuts_changed = true;
                    }
                }
                strncpy(km->hardware_id, m->hardware_id, sizeof(km->hardware_id) - 1);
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
            if (model_utf8[0] && strcmp(km->system_model_name, model_utf8) != 0) {
                settings_copy_str(km->system_model_name, sizeof(km->system_model_name), model_utf8);
                known_changed = true;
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
        } else if (g_settings->known_monitor_count < MAX_KNOWN_MONITORS) {
            KnownMonitorEntry *km = &g_settings->known_monitors[g_settings->known_monitor_count++];
            memset(km, 0, sizeof(KnownMonitorEntry));
            settings_copy_str(km->hardware_id, sizeof(km->hardware_id), m->hardware_id);
            settings_copy_str(km->legacy_id, sizeof(km->legacy_id), m->legacy_id);
            wide_to_utf8(m->device_name, km->device_name, sizeof(km->device_name));
            wide_to_utf8(m->model_name, km->system_model_name, sizeof(km->system_model_name));
            km->is_internal = m->is_internal;
            settings_copy_str(km->first_seen, sizeof(km->first_seen), now_iso);
            settings_copy_str(km->last_seen, sizeof(km->last_seen), now_iso);
            settings_copy_str(km->display_name, sizeof(km->display_name), km->system_model_name);
            known_changed = true;
        }
    }

    bool should_save = (known_changed || shortcuts_changed);

    settings_unlock();

    if (should_save) {
        settings_save_locked(g_settings);
    }
}

void brightness_refresh_monitors(void) {
    ensure_bri_locks();
    MonitorInfo *detected = (MonitorInfo *)calloc(MAX_APP_MONITORS, sizeof(MonitorInfo));
    WmiIdEntry *wmi_names = (WmiIdEntry *)calloc(MAX_APP_MONITORS, sizeof(WmiIdEntry));
    if (!detected || !wmi_names) {
        free(detected);
        free(wmi_names);
        return;
    }
    int detected_count = 0;

    char active_edids[MAX_APP_MONITORS][32];
    int active_edids_count = get_active_desktop_edids(active_edids, MAX_APP_MONITORS);

    int wmi_names_count = query_wmi_friendly_names(wmi_names, MAX_APP_MONITORS);

    /* Invalidate generation BEFORE destroying old physical handles so worker skips stale work */
    EnterCriticalSection(&g_cs);
    InterlockedIncrement(&g_monitorGeneration);
    LeaveCriticalSection(&g_cs);

    EnterCriticalSection(&g_physLock);
    cleanup_physical_monitors_locked();

    /* 1. Detect WMI monitors (internal panel) */
    detect_wmi_monitors(detected, &detected_count, active_edids, active_edids_count, wmi_names, wmi_names_count);

    /* 2. Detect external DDC/CI monitors */
    DetectEnumCtx ctx;
    ctx.out_mons = detected;
    ctx.io_count = &detected_count;
    ctx.wmi_names = wmi_names;
    ctx.wmi_names_count = wmi_names_count;
    EnumDisplayMonitors(NULL, NULL, EnumMonitorsProc, (LPARAM)&ctx);

    LeaveCriticalSection(&g_physLock);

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
}

static void set_wmi_brightness_val(const wchar_t *target_instance, int val) {
    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    bool need_uninit = (hr == S_OK || hr == S_FALSE);
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) return;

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

        BSTR bstrQuery = SysAllocString(L"SELECT * FROM WmiMonitorBrightnessMethods");
        BSTR bstrWQL = SysAllocString(L"WQL");
        IEnumWbemClassObject *pEnum = NULL;
        hr = IWbemServices_ExecQuery(pSvc, bstrWQL, bstrQuery,
                                     WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, NULL, &pEnum);
        SysFreeString(bstrQuery);
        SysFreeString(bstrWQL);

        if (SUCCEEDED(hr) && pEnum) {
            IWbemClassObject *pObj = NULL;
            IWbemClassObject *pBestObj = NULL;
            ULONG uRet = 0;
            while (IEnumWbemClassObject_Next(pEnum, WBEM_INFINITE, 1, &pObj, &uRet) == S_OK && uRet == 1) {
                if (target_instance && target_instance[0]) {
                    VARIANT vtInst;
                    VariantInit(&vtInst);
                    IWbemClassObject_Get(pObj, L"InstanceName", 0, &vtInst, 0, 0);
                    bool matched = (vtInst.vt == VT_BSTR && vtInst.bstrVal &&
                                    _wcsicmp(vtInst.bstrVal, target_instance) == 0);
                    VariantClear(&vtInst);
                    if (matched) {
                        if (pBestObj) IWbemClassObject_Release(pBestObj);
                        pBestObj = pObj;
                        break;
                    }
                }
                if (!pBestObj) {
                    pBestObj = pObj;
                } else {
                    IWbemClassObject_Release(pObj);
                }
            }
            if (pBestObj) {
                IWbemClassObject *pClass = NULL;
                BSTR bstrClassName = SysAllocString(L"WmiMonitorBrightnessMethods");
                IWbemServices_GetObject(pSvc, bstrClassName, 0, NULL, &pClass, NULL);
                SysFreeString(bstrClassName);

                if (pClass) {
                    IWbemClassObject *pInParamsDef = NULL;
                    BSTR bstrMethod = SysAllocString(L"WmiSetBrightness");
                    IWbemClassObject_GetMethod(pClass, bstrMethod, 0, &pInParamsDef, NULL);

                    if (pInParamsDef) {
                        IWbemClassObject *pInParams = NULL;
                        IWbemClassObject_SpawnInstance(pInParamsDef, 0, &pInParams);

                        if (pInParams) {
                            VARIANT vTimeout, vBright;
                            VariantInit(&vTimeout);
                            vTimeout.vt = VT_UI4;
                            vTimeout.ulVal = 1;

                            VariantInit(&vBright);
                            vBright.vt = VT_UI1;
                            vBright.bVal = (BYTE)val;

                            IWbemClassObject_Put(pInParams, L"Timeout", 0, &vTimeout, 0);
                            IWbemClassObject_Put(pInParams, L"Brightness", 0, &vBright, 0);

                            VARIANT vPath;
                            VariantInit(&vPath);
                            IWbemClassObject_Get(pBestObj, L"__PATH", 0, &vPath, 0, 0);

                            if (vPath.vt == VT_BSTR) {
                                IWbemServices_ExecMethod(pSvc, vPath.bstrVal, bstrMethod, 0, NULL, pInParams, NULL, NULL);
                            }

                            VariantClear(&vPath);
                            VariantClear(&vTimeout);
                            VariantClear(&vBright);
                            IWbemClassObject_Release(pInParams);
                        }
                        IWbemClassObject_Release(pInParamsDef);
                    }
                    SysFreeString(bstrMethod);
                    IWbemClassObject_Release(pClass);
                }
                IWbemClassObject_Release(pBestObj);
            }
            IEnumWbemClassObject_Release(pEnum);
        }
        IWbemServices_Release(pSvc);
    }
    IWbemLocator_Release(pLoc);
    if (need_uninit) CoUninitialize();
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
            *out_pct = ddc_scale_from_raw(curC - minC, maxC - minC);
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
                    *out_pct = ddc_scale_from_raw(curC - minC, maxC - minC);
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
    Sleep(30);
}

static DWORD WINAPI BrightnessWorkerProc(LPVOID lpParam) {
    (void)lpParam;

    while (!InterlockedCompareExchange(&g_workerStop, 0, 0)) {
        WaitForSingleObject(g_hWriteEvent, 200);
        if (InterlockedCompareExchange(&g_workerStop, 0, 0)) break;

        for (int i = 0; i < MAX_APP_MONITORS; i++) {
            if (InterlockedCompareExchange(&g_workerStop, 0, 0)) break;

            bool pending_bri = false;
            int target_bri = 50;
            bool is_internal = false;
            bool has_phys = false;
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

            EnterCriticalSection(&g_cs);
            if (i < g_monitorCount) {
                is_internal = g_monitors[i].is_internal;
                has_phys = g_monitors[i].has_physical_handle;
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
            }
            LeaveCriticalSection(&g_cs);

            if (!pending_bri && !pending_con && !pending_vol && !pending_pwr) {
                continue;
            }

            EnterCriticalSection(&g_physLock);
            if (InterlockedCompareExchange(&g_monitorGeneration, 0, 0) == gen) {
                if (pending_bri) {
                    if (is_internal) {
                        daemon_log("BrightnessWorker: setting WMI brightness=%d", target_bri);
                        set_wmi_brightness_val(wmi_inst, target_bri);
                    } else if (has_phys) {
                        DWORD raw_vcp = ddc_scale_to_raw(target_bri, (max_bri > 0) ? (DWORD)max_bri : 100);
                        DWORD raw_hl = (max_bri > min_bri)
                            ? ((DWORD)min_bri + ddc_scale_to_raw(target_bri, (DWORD)(max_bri - min_bri)))
                            : (DWORD)target_bri;
                        BOOL ok = SetVCPFeature(phys, 0x10, raw_vcp);
                        DWORD err1 = ok ? 0 : GetLastError();
                        DWORD err2 = 0;
                        if (!ok) {
                            ok = SetMonitorBrightness(phys, raw_hl);
                            err2 = ok ? 0 : GetLastError();
                        }
                        if (!ok) {
                            HANDLE fresh = NULL;
                            if (reacquire_physical_handle_locked(i, dev_name, phys_idx, has_phys, phys, gen, &fresh)) {
                                phys = fresh;
                                ok = SetVCPFeature(fresh, 0x10, raw_vcp);
                                if (!ok) ok = SetMonitorBrightness(fresh, raw_hl);
                                daemon_log("BrightnessWorker: reacquired handle=%p retry=%d", fresh, ok);
                            }
                        }
                        daemon_log("BrightnessWorker: mon[%d] phys=%p target=%d raw=%lu ok=%d (err1=%lu err2=%lu)",
                                   i, phys, target_bri, raw_vcp, ok, err1, err2);
                        Sleep(30);
                    }
                }

                if (!is_internal && has_phys && pending_con) {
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
                        }
                        LeaveCriticalSection(&g_cs);
                    }
                }

                if (!is_internal && has_phys && pending_vol) {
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
                        }
                        LeaveCriticalSection(&g_cs);
                    }
                }

                if (!is_internal && has_phys && pending_pwr) {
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
                    Sleep(30);
                }
            }
            LeaveCriticalSection(&g_physLock);
        }
    }

    return 0;
}

void brightness_init(HWND main_hwnd, AppSettings *settings) {
    ensure_bri_locks();
    g_mainHwnd = main_hwnd;
    g_settings = settings;
    g_hWriteEvent = CreateEventW(NULL, FALSE, FALSE, NULL);
    InterlockedExchange(&g_workerStop, 0);
    brightness_refresh_monitors();

    g_hWorkerThread = CreateThread(NULL, 0, BrightnessWorkerProc, NULL, 0, NULL);
}

void brightness_cleanup(void) {
    InterlockedExchange(&g_workerStop, 1);
    if (g_hWriteEvent) SetEvent(g_hWriteEvent);

    bool thread_exited = true;
    if (g_hWorkerThread) {
        DWORD waitRes = WaitForSingleObject(g_hWorkerThread, 5000);
        if (waitRes != WAIT_OBJECT_0) {
            thread_exited = false;
        }
        CloseHandle(g_hWorkerThread);
        g_hWorkerThread = NULL;
    }

    if (thread_exited) {
        if (g_hWriteEvent) {
            CloseHandle(g_hWriteEvent);
            g_hWriteEvent = NULL;
        }
        ensure_bri_locks();
        EnterCriticalSection(&g_physLock);
        cleanup_physical_monitors_locked();
        LeaveCriticalSection(&g_physLock);
    }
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

static void notify_brightness_ui(const char *hardware_id, int brightness) {
    flyout_update_values();
    if (hardware_id && *hardware_id) {
        settings_ui_on_brightness_changed(hardware_id, brightness);
    }
}

void brightness_set_direct(int index, int brightness) {
    ensure_bri_locks();
    if (brightness < 0) brightness = 0;
    if (brightness > 100) brightness = 100;

    char hw_id[128] = "";
    EnterCriticalSection(&g_cs);
    if (index >= 0 && index < g_monitorCount) {
        g_monitors[index].current_brightness = brightness;
        g_targetBrightness[index] = brightness;
        g_pendingWrite[index] = true;
        strncpy(hw_id, g_monitors[index].hardware_id, sizeof(hw_id) - 1);
        if (g_hWriteEvent) SetEvent(g_hWriteEvent);
    }
    LeaveCriticalSection(&g_cs);

    if (hw_id[0]) {
        notify_brightness_ui(hw_id, brightness);
    }
}

bool brightness_set_by_hardware_id(const char *hardware_id, int brightness) {
    if (!hardware_id || !*hardware_id) return false;
    ensure_bri_locks();
    if (brightness < 0) brightness = 0;
    if (brightness > 100) brightness = 100;

    char matched_id[128] = "";
    EnterCriticalSection(&g_cs);
    for (int i = 0; i < g_monitorCount; i++) {
        if (_stricmp(g_monitors[i].hardware_id, hardware_id) == 0 ||
            (g_monitors[i].legacy_id[0] && _stricmp(g_monitors[i].legacy_id, hardware_id) == 0)) {
            g_monitors[i].current_brightness = brightness;
            g_targetBrightness[i] = brightness;
            g_pendingWrite[i] = true;
            settings_copy_str(matched_id, sizeof(matched_id), g_monitors[i].hardware_id);
            if (g_hWriteEvent) SetEvent(g_hWriteEvent);
            break;
        }
    }
    LeaveCriticalSection(&g_cs);

    if (matched_id[0]) {
        notify_brightness_ui(matched_id, brightness);
        return true;
    }
    return false;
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
            }
        } else {
            *is_set = false;
            *pending_val = delta;
            *pending = true;
        }
    }
}

void brightness_adjust_feature(const char *target_id, int feature, int action, int value) {
    ensure_bri_locks();
    typedef struct {
        char hw_id[128];
        int val;
    } AdjEvent;
    AdjEvent updated[MAX_APP_MONITORS];
    int updated_count = 0;
    bool queued_any = false;

    EnterCriticalSection(&g_cs);
    bool match_all = (!target_id || !*target_id || _stricmp(target_id, "ALL") == 0);

    for (int i = 0; i < g_monitorCount; i++) {
        if (match_all ||
            _stricmp(g_monitors[i].hardware_id, target_id) == 0 ||
            (g_monitors[i].legacy_id[0] && _stricmp(g_monitors[i].legacy_id, target_id) == 0)) {

            if (feature == DDC_FEATURE_BRIGHTNESS) {
                int cur = g_monitors[i].current_brightness;
                int next = ddc_compute_next_value(cur, action, value, 0, 100);
                daemon_log("brightness_adjust: mon[%d] '%ls' %d -> %d", i, g_monitors[i].display_name, cur, next);
                g_monitors[i].current_brightness = next;
                g_targetBrightness[i] = next;
                g_pendingWrite[i] = true;

                settings_copy_str(updated[updated_count].hw_id, sizeof(updated[updated_count].hw_id), g_monitors[i].hardware_id);
                updated[updated_count].val = next;
                updated_count++;
                queued_any = true;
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
                }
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
    if (g_settings) {
        settings_lock();
        for (int k = 0; k < g_settings->known_monitor_count && out_count < max_count; k++) {
            const KnownMonitorEntry *km = &g_settings->known_monitors[k];
            KnownMonitorView *v = &out_list[out_count];
            memset(v, 0, sizeof(KnownMonitorView));

            strncpy(v->hardware_id, km->hardware_id, sizeof(v->hardware_id) - 1);
            strncpy(v->legacy_id, km->legacy_id, sizeof(v->legacy_id) - 1);
            utf8_to_wide(km->device_name, v->device_name, 256);
            utf8_to_wide(km->system_model_name, v->system_model_name, 128);
            utf8_to_wide(km->nickname, v->nickname, 64);
            v->is_internal = km->is_internal;
            strncpy(v->last_seen, km->last_seen, sizeof(v->last_seen) - 1);

            for (int m = 0; m < live_count; m++) {
                if (_stricmp(live[m].hardware_id, km->hardware_id) == 0 ||
                    (!km->is_internal && live[m].legacy_id[0] && _stricmp(live[m].legacy_id, km->hardware_id) == 0)) {
                    v->is_connected = true;
                    v->current_brightness = live[m].current_brightness;
                    break;
                }
            }

            if (v->nickname[0]) {
                wcsncpy(v->display_name, v->nickname, 127);
            } else {
                wcsncpy(v->display_name, v->system_model_name, 127);
            }
            out_count++;
        }
        settings_unlock();
    }

    /* Fallback if KnownMonitors hasn't populated any yet */
    for (int m = 0; m < live_count && out_count < max_count; m++) {
        bool already = false;
        for (int o = 0; o < out_count; o++) {
            if (_stricmp(out_list[o].hardware_id, live[m].hardware_id) == 0) {
                already = true;
                break;
            }
        }
        if (!already) {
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
            v->current_brightness = live[m].current_brightness;
        }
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

    EnterCriticalSection(&g_cs);
    for (int m = 0; m < g_monitorCount; m++) {
        if (_stricmp(g_monitors[m].hardware_id, hardware_id) == 0) {
            wcsncpy(g_monitors[m].nickname, start, 63);
            g_monitors[m].nickname[63] = L'\0';
            wcsncpy(g_monitors[m].display_name,
                    start[0] ? start : g_monitors[m].model_name, 127);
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
        if (_stricmp(g_settings->known_monitors[k].hardware_id, hardware_id) == 0 ||
            (g_settings->known_monitors[k].legacy_id[0] &&
             _stricmp(g_settings->known_monitors[k].legacy_id, hardware_id) == 0)) {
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
