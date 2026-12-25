#define _CRT_SECURE_NO_WARNINGS
#include "tray.h"
#include "resource.h"
#include "magnification_effect.h"
#include "taskbar_engine.h"
#include "flyout.h"
#include "brightness.h"
#include "settings_ui.h"
#include "ui_common.h"
#include "updater.h"
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

void daemon_log(const char *fmt, ...);

static NOTIFYICONDATAW g_nid;
static NOTIFYICONDATAW g_iconNids[MAX_TRAY_ICONS];
static HWND g_hwnd = NULL;
static HINSTANCE g_hInstance = NULL;
static UINT g_uTaskbarRestartMsg = 0;

UINT tray_get_taskbar_restart_msg(void) {
    return g_uTaskbarRestartMsg;
}

static bool g_badgeEnabled = true;

static HICON stamp_update_dot_on_icon(HICON hBase) {
    if (!hBase) return NULL;
    int sz = GetSystemMetrics(SM_CXSMICON);
    if (sz < 16) sz = 16;

    ICONINFO ii;
    memset(&ii, 0, sizeof(ii));
    if (!GetIconInfo(hBase, &ii)) return hBase;

    HDC hdcScreen = GetDC(NULL);
    if (!hdcScreen) {
        if (ii.hbmColor) DeleteObject(ii.hbmColor);
        if (ii.hbmMask) DeleteObject(ii.hbmMask);
        return hBase;
    }

    BITMAPINFO bmi;
    memset(&bmi, 0, sizeof(bmi));
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = sz;
    bmi.bmiHeader.biHeight = -sz; /* top-down */
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    DWORD *bits = NULL;
    HBITMAP hColor = CreateDIBSection(hdcScreen, &bmi, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
    if (!hColor || !bits) {
        if (hColor) DeleteObject(hColor);
        ReleaseDC(NULL, hdcScreen);
        if (ii.hbmColor) DeleteObject(ii.hbmColor);
        if (ii.hbmMask) DeleteObject(ii.hbmMask);
        return hBase;
    }
    memset(bits, 0, (size_t)(sz * sz * 4));

    bool copied = false;
    if (ii.hbmColor) {
        BITMAP bm;
        memset(&bm, 0, sizeof(bm));
        if (GetObject(ii.hbmColor, sizeof(bm), &bm) > 0 && bm.bmWidth == sz && bm.bmHeight == sz && bm.bmBitsPixel == 32) {
            if (GetDIBits(hdcScreen, ii.hbmColor, 0, (UINT)sz, bits, &bmi, DIB_RGB_COLORS) > 0) {
                copied = true;
            }
        }
    }
    if (!copied) {
        HDC hdcMem = CreateCompatibleDC(hdcScreen);
        if (hdcMem) {
            HBITMAP hOld = (HBITMAP)SelectObject(hdcMem, hColor);
            DrawIconEx(hdcMem, 0, 0, hBase, sz, sz, 0, NULL, DI_NORMAL);
            GdiFlush();
            SelectObject(hdcMem, hOld);
            DeleteDC(hdcMem);
        }
    }

    /* Check whether the source icon uses alpha channel; if every pixel has alpha=0, apply mask */
    bool hasAlpha = false;
    for (int i = 0; i < sz * sz; i++) {
        if ((bits[i] >> 24) != 0) { hasAlpha = true; break; }
    }
    if (!hasAlpha && ii.hbmMask) {
        DWORD *maskBits = (DWORD *)calloc((size_t)(sz * sz), sizeof(DWORD));
        if (maskBits && GetDIBits(hdcScreen, ii.hbmMask, 0, (UINT)sz, maskBits, &bmi, DIB_RGB_COLORS) > 0) {
            for (int i = 0; i < sz * sz; i++) {
                bool transparent = ((maskBits[i] & 0x00FFFFFF) != 0);
                DWORD a = transparent ? 0 : 255;
                bits[i] = (a << 24) | (bits[i] & 0x00FFFFFF);
            }
        }
        if (maskBits) free(maskBits);
    }

    if (ii.hbmColor) DeleteObject(ii.hbmColor);
    if (ii.hbmMask) DeleteObject(ii.hbmMask);

    /* Composite an anti-aliased red dot in the top-right corner */
    double r = (double)sz * 0.23;
    if (r < 3.2) r = 3.2;
    double cx = (double)sz - r - 0.5;
    double cy = r + 0.5;

    for (int y = 0; y < sz; y++) {
        for (int x = 0; x < sz; x++) {
            double dx = ((double)x + 0.5) - cx;
            double dy = ((double)y + 0.5) - cy;
            double dist = sqrt(dx * dx + dy * dy);
            double cov = (r + 0.5) - dist;
            if (cov <= 0.0) continue;
            if (cov > 1.0) cov = 1.0;

            DWORD sa = (DWORD)(cov * 255.0 + 0.5);
            if (sa == 0) continue;
            DWORD sr = (232 * sa) / 255;
            DWORD sg = (48 * sa) / 255;
            DWORD sb = (48 * sa) / 255;

            DWORD dst = bits[y * sz + x];
            DWORD da = (dst >> 24) & 0xFF;
            DWORD dr = (dst >> 16) & 0xFF;
            DWORD dg = (dst >> 8) & 0xFF;
            DWORD db = dst & 0xFF;
            DWORD inv = 255 - sa;

            DWORD oa = sa + (da * inv) / 255;
            DWORD or_ = sr + (dr * inv) / 255;
            DWORD og = sg + (dg * inv) / 255;
            DWORD ob = sb + (db * inv) / 255;
            if (oa > 255) oa = 255;
            if (or_ > 255) or_ = 255;
            if (og > 255) og = 255;
            if (ob > 255) ob = 255;

            bits[y * sz + x] = (oa << 24) | (or_ << 16) | (og << 8) | ob;
        }
    }

    HBITMAP hMask = CreateBitmap(sz, sz, 1, 1, NULL);
    ReleaseDC(NULL, hdcScreen);

    ICONINFO outIi;
    memset(&outIi, 0, sizeof(outIi));
    outIi.fIcon = TRUE;
    outIi.hbmMask = hMask;
    outIi.hbmColor = hColor;
    HICON hOut = CreateIconIndirect(&outIi);

    if (hMask) DeleteObject(hMask);
    DeleteObject(hColor);

    if (!hOut) return hBase;
    DestroyIcon(hBase);
    return hOut;
}

static HICON get_tray_icon(bool with_badge) {
    int iconId = ui_is_system_light_theme() ? IDI_LOGO_BLACK : IDI_LOGO_WHITE;
    HICON hIcon = (HICON)LoadImageW(g_hInstance, MAKEINTRESOURCEW(iconId), IMAGE_ICON,
                                    GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON),
                                    LR_DEFAULTCOLOR);
    if (hIcon && with_badge && g_badgeEnabled && updater_has_available_update()) {
        hIcon = stamp_update_dot_on_icon(hIcon);
    }
    return hIcon;
}

static ULONGLONG g_lbuttonSuppressTick = 0;
static ULONGLONG g_rbuttonSuppressTick = 0;

static HICON render_text_tray_icon(const wchar_t *text, COLORREF color, const char *font_name) {
    int sz = GetSystemMetrics(SM_CXSMICON);
    if (sz < 16) sz = 16;

    HDC hdcScreen = GetDC(NULL);
    if (!hdcScreen) return NULL;
    HDC hdcMem = CreateCompatibleDC(hdcScreen);
    if (!hdcMem) { ReleaseDC(NULL, hdcScreen); return NULL; }

    /* Render large on a scratch canvas so we can crop tightly to the ink bbox
       and eliminate font ascender/descender/internal-leading waste. */
    int srcW = sz * 6;
    int srcH = sz * 4;
    BITMAPINFO srcBmi;
    memset(&srcBmi, 0, sizeof(srcBmi));
    srcBmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    srcBmi.bmiHeader.biWidth = srcW;
    srcBmi.bmiHeader.biHeight = -srcH; /* top-down */
    srcBmi.bmiHeader.biPlanes = 1;
    srcBmi.bmiHeader.biBitCount = 32;
    srcBmi.bmiHeader.biCompression = BI_RGB;

    DWORD *srcBits = NULL;
    HBITMAP hSrc = CreateDIBSection(hdcScreen, &srcBmi, DIB_RGB_COLORS, (void **)&srcBits, NULL, 0);
    if (!hSrc || !srcBits) {
        if (hSrc) DeleteObject(hSrc);
        DeleteDC(hdcMem);
        ReleaseDC(NULL, hdcScreen);
        return NULL;
    }
    memset(srcBits, 0, (size_t)(srcW * srcH * 4));

    HBITMAP hOldBmp = (HBITMAP)SelectObject(hdcMem, hSrc);
    int fontH = (sz * 32) / 10;

    wchar_t fontW[32] = L"Segoe UI";
    if (font_name && font_name[0]) {
        MultiByteToWideChar(CP_UTF8, 0, font_name, -1, fontW, 32);
    }

    HFONT hFont = CreateFontW(-fontH, 0, 0, 0, FW_EXTRABOLD, FALSE, FALSE, FALSE,
                              DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                              ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, fontW);
    HFONT hOldFont = (HFONT)SelectObject(hdcMem, hFont ? hFont : GetStockObject(DEFAULT_GUI_FONT));
    SetBkMode(hdcMem, TRANSPARENT);
    SetTextColor(hdcMem, RGB(255, 255, 255));

    RECT rcSrc = { 0, 0, srcW, srcH };
    /* Measure reference digit height so short glyphs (e.g. "--") aren't inflated. */
    DrawTextW(hdcMem, L"8", -1, &rcSrc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    GdiFlush();
    int refMinY = srcH, refMaxY = -1;
    for (int y = 0; y < srcH; y++) {
        const DWORD *row = srcBits + y * srcW;
        for (int x = 0; x < srcW; x++) {
            if ((row[x] & 0x00FFFFFF) != 0) {
                if (y < refMinY) refMinY = y;
                if (y > refMaxY) refMaxY = y;
            }
        }
    }
    int refInkH = (refMaxY >= refMinY) ? (refMaxY - refMinY + 1) : 0;

    memset(srcBits, 0, (size_t)(srcW * srcH * 4));
    /* Slightly tighten tracking for 3+ character strings (e.g. "100"). */
    if (text && wcslen(text) >= 3) {
        SetTextCharacterExtra(hdcMem, -(fontH / 16));
    }
    DrawTextW(hdcMem, text, -1, &rcSrc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SetTextCharacterExtra(hdcMem, 0);
    GdiFlush();

    SelectObject(hdcMem, hOldFont);
    if (hFont) DeleteObject(hFont);
    SelectObject(hdcMem, hOldBmp);
    DeleteDC(hdcMem);

    /* Find tight ink bounding box */
    int minX = srcW, minY = srcH, maxX = -1, maxY = -1;
    for (int y = 0; y < srcH; y++) {
        const DWORD *row = srcBits + y * srcW;
        for (int x = 0; x < srcW; x++) {
            DWORD px = row[x];
            if ((px & 0x00FFFFFF) != 0) {
                if (x < minX) minX = x;
                if (x > maxX) maxX = x;
                if (y < minY) minY = y;
                if (y > maxY) maxY = y;
            }
        }
    }

    BITMAPINFO bmi;
    memset(&bmi, 0, sizeof(bmi));
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = sz;
    bmi.bmiHeader.biHeight = -sz; /* top-down */
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    DWORD *bits = NULL;
    HBITMAP hColor = CreateDIBSection(hdcScreen, &bmi, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
    if (!hColor || !bits) {
        if (hColor) DeleteObject(hColor);
        DeleteObject(hSrc);
        ReleaseDC(NULL, hdcScreen);
        return NULL;
    }
    memset(bits, 0, (size_t)(sz * sz * 4));

    if (maxX >= minX && maxY >= minY) {
        int inkW = maxX - minX + 1;
        int inkH = maxY - minY + 1;

        /* Uniform scaling within a 1px margin, capped at the reference digit height. */
        double inner = (double)(sz > 4 ? sz - 2 : sz);
        double maxScale = inner / (double)(refInkH > 0 ? refInkH : inkH);
        double fitX = inner / (double)inkW;
        double fitY = inner / (double)inkH;
        double scale = (fitX < fitY) ? fitX : fitY;
        if (scale > maxScale) scale = maxScale;

        double dstW = (double)inkW * scale;
        double dstH = (double)inkH * scale;
        double offX = ((double)sz - dstW) * 0.5;
        double offY = ((double)sz - dstH) * 0.5;

        BYTE tr = GetRValue(color);
        BYTE tg = GetGValue(color);
        BYTE tb = GetBValue(color);

        for (int dy = 0; dy < sz; dy++) {
            double dyRel = (double)dy - offY;
            if (dyRel + 1.0 <= 0.0 || dyRel >= dstH) continue;
            double sy0 = (double)minY + dyRel / scale;
            double sy1 = (double)minY + (dyRel + 1.0) / scale;
            int iy0 = (int)sy0;
            int iy1 = (int)sy1 + 1;
            if (iy0 < minY) iy0 = minY;
            if (iy1 > maxY + 1) iy1 = maxY + 1;

            for (int dx = 0; dx < sz; dx++) {
                double dxRel = (double)dx - offX;
                if (dxRel + 1.0 <= 0.0 || dxRel >= dstW) continue;
                double sx0 = (double)minX + dxRel / scale;
                double sx1 = (double)minX + (dxRel + 1.0) / scale;
                int ix0 = (int)sx0;
                int ix1 = (int)sx1 + 1;
                if (ix0 < minX) ix0 = minX;
                if (ix1 > maxX + 1) ix1 = maxX + 1;

                DWORD sum = 0;
                int samples = 0;
                for (int sy = iy0; sy < iy1; sy++) {
                    const DWORD *row = srcBits + sy * srcW;
                    for (int sx = ix0; sx < ix1; sx++) {
                        DWORD px = row[sx];
                        sum += ((px & 0xFF) + ((px >> 8) & 0xFF) + ((px >> 16) & 0xFF)) / 3;
                        samples++;
                    }
                }
                if (samples == 0 || sum == 0) continue;
                DWORD a = sum / (DWORD)samples;
                /* Slight contrast boost so thin strokes stay crisp at 16x16 */
                a = (a * 13) / 10;
                if (a > 255) a = 255;
                DWORD r = (tr * a) / 255;
                DWORD g = (tg * a) / 255;
                DWORD b = (tb * a) / 255;
                bits[dy * sz + dx] = (a << 24) | (r << 16) | (g << 8) | b;
            }
        }
    }

    DeleteObject(hSrc);

    HBITMAP hMask = CreateBitmap(sz, sz, 1, 1, NULL);
    ReleaseDC(NULL, hdcScreen);

    ICONINFO ii;
    memset(&ii, 0, sizeof(ii));
    ii.fIcon = TRUE;
    ii.hbmMask = hMask;
    ii.hbmColor = hColor;
    HICON hIcon = CreateIconIndirect(&ii);

    if (hMask) DeleteObject(hMask);
    DeleteObject(hColor);
    return hIcon;
}

static int find_primary_monitor_index(int count, bool require_brightness) {
    int fallback = -1;
    for (int i = 0; i < count; i++) {
        MonitorInfo mi;
        if (!brightness_get_info(i, &mi)) continue;
        if (require_brightness && !mi.supports_brightness) continue;
        if (mi.is_primary) return i;
        if (fallback < 0) fallback = i;
    }
    return fallback;
}

static bool tray_icon_refers_to_monitor(const TrayIconConfig *cfg) {
    if (!cfg) return false;
    return cfg->metric == TRAY_METRIC_BRIGHTNESS ||
           cfg->metric == TRAY_METRIC_CONTRAST ||
           cfg->metric == TRAY_METRIC_VOLUME;
}

static bool resolve_metric_text(const TrayIconConfig *cfg, const AppSettings *settings,
                                wchar_t *outText, size_t outTextLen,
                                wchar_t *outTip, size_t outTipLen,
                                bool *outHasValue) {
    if (outHasValue) *outHasValue = true;
    if (!cfg || cfg->metric == TRAY_METRIC_ICON) {
        wcsncpy(outTip, L"SmartTaskbar++", outTipLen - 1);
        outTip[outTipLen - 1] = L'\0';
        return false;
    }

    if (cfg->metric == TRAY_METRIC_KELVIN) {
        int k = settings ? settings->color_temp_kelvin : 6500;
        swprintf(outText, outTextLen, L"%d", k / 100);
        swprintf(outTip, outTipLen, L"SmartTaskbar++: Color Temp %dK", k);
        return true;
    }

    int count = brightness_get_count();
    int matchedVal = -1;
    wchar_t monLabel[64] = L"Display";
    char resolvedTarget[128] = "";
    const char *targetId = cfg->target_monitor_id;
    if (targetId && *targetId && _stricmp(targetId, "ALL") != 0 &&
        _stricmp(targetId, "PRIMARY") != 0 &&
        brightness_resolve_monitor_id(targetId, resolvedTarget, sizeof(resolvedTarget))) {
        targetId = resolvedTarget;
    }

    if (cfg->metric == TRAY_METRIC_BRIGHTNESS) {
        if (_stricmp(cfg->target_monitor_id, "ALL") == 0) {
            int sum = 0, n = 0;
            for (int i = 0; i < count; i++) {
                MonitorInfo mi;
                if (brightness_get_info(i, &mi) && mi.supports_brightness) {
                    sum += mi.current_brightness;
                    n++;
                }
            }
            if (n > 0) matchedVal = sum / n;
            wcsncpy(monLabel, L"All Displays", 63);
        } else {
            int primaryIdx = find_primary_monitor_index(count, true);
            for (int i = 0; i < count; i++) {
                MonitorInfo mi;
                if (!brightness_get_info(i, &mi) || !mi.supports_brightness) continue;
                bool isMatch = (_stricmp(cfg->target_monitor_id, "PRIMARY") == 0) ? (i == primaryIdx) :
                               (_stricmp(targetId, mi.hardware_id) == 0);
                if (isMatch) {
                    matchedVal = mi.current_brightness;
                    wcsncpy(monLabel, mi.display_name[0] ? mi.display_name : mi.model_name, 63);
                    monLabel[63] = L'\0';
                    break;
                }
            }
        }
        if (matchedVal >= 0) {
            swprintf(outText, outTextLen, L"%d", matchedVal);
            swprintf(outTip, outTipLen, L"%ls: Brightness %d%%", monLabel, matchedVal);
        } else {
            if (outHasValue) *outHasValue = false;
            wcsncpy(outText, L"--", outTextLen - 1);
            outText[outTextLen - 1] = L'\0';
            swprintf(outTip, outTipLen, L"%ls: Brightness N/A", monLabel);
        }
        return true;
    }

    /* Contrast / Volume: read from cached MonitorInfo values */
    const wchar_t *mName = (cfg->metric == TRAY_METRIC_CONTRAST) ? L"Contrast" : L"Volume";
    if (_stricmp(cfg->target_monitor_id, "ALL") == 0) {
        int sum = 0, n = 0;
        for (int i = 0; i < count; i++) {
            MonitorInfo mi;
            if (!brightness_get_info(i, &mi)) continue;
            int val = (cfg->metric == TRAY_METRIC_CONTRAST) ? mi.current_contrast : mi.current_volume;
            if (val >= 0) { sum += val; n++; }
        }
        if (n > 0) matchedVal = sum / n;
        wcsncpy(monLabel, L"All Displays", 63);
    } else {
        int primaryIdx = find_primary_monitor_index(count, false);
        for (int i = 0; i < count; i++) {
            MonitorInfo mi;
            if (!brightness_get_info(i, &mi)) continue;
            bool isMatch = (_stricmp(cfg->target_monitor_id, "PRIMARY") == 0) ? (i == primaryIdx) :
                           (_stricmp(targetId, mi.hardware_id) == 0);
            if (isMatch) {
                matchedVal = (cfg->metric == TRAY_METRIC_CONTRAST) ? mi.current_contrast : mi.current_volume;
                wcsncpy(monLabel, mi.display_name[0] ? mi.display_name : mi.model_name, 63);
                monLabel[63] = L'\0';
                break;
            }
        }
    }
    if (matchedVal >= 0) {
        swprintf(outText, outTextLen, L"%d", matchedVal);
        swprintf(outTip, outTipLen, L"%ls: %ls %d%%", monLabel, mName, matchedVal);
    } else {
        if (outHasValue) *outHasValue = false;
        wcsncpy(outText, L"--", outTextLen - 1);
        outText[outTextLen - 1] = L'\0';
        swprintf(outTip, outTipLen, L"%ls: %ls N/A", monLabel, mName);
    }
    return true;
}

static void tray_delete_slot(NOTIFYICONDATAW *nid) {
    if (!nid || !nid->hWnd) return;
    Shell_NotifyIconW(NIM_DELETE, nid);
    if (nid->hIcon) DestroyIcon(nid->hIcon);
    memset(nid, 0, sizeof(NOTIFYICONDATAW));
}

static void tray_delete_all_configured_icons(void) {
    for (int i = 0; i < MAX_TRAY_ICONS; i++) {
        tray_delete_slot(&g_iconNids[i]);
    }
}

void tray_sync_icons(const AppSettings *settings) {
    if (!g_hwnd) return;
    if (settings) {
        g_badgeEnabled = settings->show_update_badge;
    }
    bool wantBadge = g_badgeEnabled && updater_has_available_update();
    int desired = (settings && settings->tray_icon_count > 0) ? settings->tray_icon_count : 0;
    if (desired > MAX_TRAY_ICONS) desired = MAX_TRAY_ICONS;

    wchar_t txts[MAX_TRAY_ICONS][16];
    wchar_t tips[MAX_TRAY_ICONS][128];
    bool isText[MAX_TRAY_ICONS];
    bool show[MAX_TRAY_ICONS];
    int visible = 0;

    for (int i = 0; i < desired; i++) {
        const TrayIconConfig *cfg = &settings->tray_icons[i];
        bool hasValue = true;
        isText[i] = resolve_metric_text(cfg, settings, txts[i], 16, tips[i], 128, &hasValue);
        bool refMon = tray_icon_refers_to_monitor(cfg);
        bool available = !refMon || (brightness_monitor_target_available(cfg->target_monitor_id) && hasValue);
        show[i] = available || !cfg->hide_when_display_hidden;
        if (show[i]) visible++;
    }

    /* When no configured icon remains visible, show the default icon so the tray stays reachable. */
    if (visible == 0) {
        tray_delete_all_configured_icons();
        if (!g_nid.hWnd) {
            tray_init(g_hwnd, g_hInstance);
        } else {
            tray_update_icon();
        }
        return;
    }

    /* Configured icons occupy fixed slots g_iconNids[i] with stable uID = i + 2,
       so hiding one icon never shifts or swaps another icon's identity/position. */
    tray_delete_slot(&g_nid);

    bool badgeApplied = false;
    for (int i = 0; i < MAX_TRAY_ICONS; i++) {
        if (i >= desired || !show[i]) {
            tray_delete_slot(&g_iconNids[i]);
            continue;
        }

        const TrayIconConfig *cfg = &settings->tray_icons[i];
        bool applyBadge = wantBadge && !badgeApplied;
        HICON hIcon = isText[i] ? render_text_tray_icon(txts[i], (COLORREF)cfg->text_color, cfg->font_name) : get_tray_icon(false);
        if (!hIcon) hIcon = get_tray_icon(false);
        if (hIcon && applyBadge) {
            hIcon = stamp_update_dot_on_icon(hIcon);
            badgeApplied = true;
        }

        NOTIFYICONDATAW *nid = &g_iconNids[i];
        bool isNew = (nid->hWnd == NULL);
        HICON hOld = nid->hIcon;

        memset(nid, 0, sizeof(*nid));
        nid->cbSize = sizeof(*nid);
        nid->hWnd = g_hwnd;
        nid->uID = (UINT)(i + 2);
        nid->uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
        nid->uCallbackMessage = WM_APP_TRAYMSG;
        nid->hIcon = hIcon;
        wcsncpy(nid->szTip, tips[i], (sizeof(nid->szTip) / sizeof(wchar_t)) - 1);

        Shell_NotifyIconW(isNew ? NIM_ADD : NIM_MODIFY, nid);
        if (hOld) DestroyIcon(hOld);
    }
}

void tray_update_icon(void) {
    if (!g_hwnd || !g_nid.hWnd) return;
    HICON hNewIcon = get_tray_icon(true);
    if (!hNewIcon) return;
    HICON hOldIcon = g_nid.hIcon;
    g_nid.hIcon = hNewIcon;
    wcsncpy(g_nid.szTip, L"SmartTaskbar++", (sizeof(g_nid.szTip) / sizeof(wchar_t)) - 1);
    g_nid.szTip[(sizeof(g_nid.szTip) / sizeof(wchar_t)) - 1] = L'\0';
    g_nid.uFlags = NIF_ICON | NIF_TIP;
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
    if (hOldIcon) DestroyIcon(hOldIcon);
}

void tray_init(HWND hwnd, HINSTANCE hInstance) {
    g_hwnd = hwnd;
    g_hInstance = hInstance;
    g_uTaskbarRestartMsg = RegisterWindowMessageW(L"TaskbarCreated");

    if (g_nid.hIcon) {
        DestroyIcon(g_nid.hIcon);
        g_nid.hIcon = NULL;
    }

    memset(&g_nid, 0, sizeof(NOTIFYICONDATAW));
    g_nid.cbSize = sizeof(NOTIFYICONDATAW);
    g_nid.hWnd = hwnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    g_nid.uCallbackMessage = WM_APP_TRAYMSG;
    g_nid.hIcon = get_tray_icon(true);
    wcsncpy(g_nid.szTip, L"SmartTaskbar++", sizeof(g_nid.szTip) / sizeof(wchar_t) - 1);

    BOOL res = FALSE;
    for (int attempt = 0; attempt < 5; attempt++) {
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        res = Shell_NotifyIconW(NIM_ADD, &g_nid);
        daemon_log("tray_init: attempt %d, hIcon=%p, NIM_ADD result=%d, GetLastError=%lu",
                   attempt + 1, (void *)g_nid.hIcon, res, GetLastError());
        if (res) break;
        Sleep(200);
    }
}

void tray_cleanup(void) {
    tray_delete_all_configured_icons();
    tray_delete_slot(&g_nid);
}

void tray_launch_settings(HWND hwnd) {
    settings_ui_show(hwnd);
}

UINT tray_get_primary_uid(void) {
    if (g_nid.hWnd) return g_nid.uID;
    for (int i = 0; i < MAX_TRAY_ICONS; i++) {
        if (g_iconNids[i].hWnd) return g_iconNids[i].uID;
    }
    return 0;
}

bool tray_show_update_balloon(const wchar_t *title, const wchar_t *message) {
    if (!g_hwnd || !title || !message) return false;
    UINT targetUid = tray_get_primary_uid();
    if (targetUid == 0) return false;
    NOTIFYICONDATAW nid;
    memset(&nid, 0, sizeof(nid));
    nid.cbSize = sizeof(nid);
    nid.hWnd = g_hwnd;
    nid.uID = targetUid;
    nid.uFlags = NIF_INFO;
    nid.dwInfoFlags = NIIF_INFO | NIIF_RESPECT_QUIET_TIME;
    wcsncpy(nid.szInfoTitle, title, (sizeof(nid.szInfoTitle) / sizeof(wchar_t)) - 1);
    wcsncpy(nid.szInfo, message, (sizeof(nid.szInfo) / sizeof(wchar_t)) - 1);
    return Shell_NotifyIconW(NIM_MODIFY, &nid) != FALSE;
}

static void record_tray_button_down(bool is_right) {
    ULONGLONG *pSuppress = is_right ? &g_rbuttonSuppressTick : &g_lbuttonSuppressTick;
    *pSuppress = (flyout_is_visible() || flyout_consume_recent_dismiss(250))
        ? GetTickCount64() : 0;
}

static TrayClickAction resolve_click_action(const AppSettings *settings, UINT iconUid, bool is_right,
                                            char *outEffect, size_t outEffectLen) {
    if (outEffect && outEffectLen > 0) outEffect[0] = '\0';
    int idx = (iconUid >= 2) ? (int)(iconUid - 2) : -1;
    if (idx >= 0 && idx < settings->tray_icon_count && idx < MAX_TRAY_ICONS) {
        int overrideAct = is_right
            ? settings->tray_icons[idx].right_click_action
            : settings->tray_icons[idx].click_action;
        if (overrideAct >= 0 && overrideAct <= 5) {
            const char *eff = is_right
                ? settings->tray_icons[idx].right_click_effect
                : settings->tray_icons[idx].click_effect;
            if (outEffect && outEffectLen > 0 && eff) {
                strncpy(outEffect, eff, outEffectLen - 1);
                outEffect[outEffectLen - 1] = '\0';
            }
            return (TrayClickAction)overrideAct;
        }
    }
    const char *eff = is_right ? settings->right_click_effect : settings->click_effect;
    if (outEffect && outEffectLen > 0 && eff) {
        strncpy(outEffect, eff, outEffectLen - 1);
        outEffect[outEffectLen - 1] = '\0';
    }
    return is_right ? settings->right_click_action : settings->click_action;
}

static void handle_tray_click(HWND hwnd, AppSettings *settings, bool is_right, UINT iconUid) {
    if (!settings) return;
    ULONGLONG *pSuppress = is_right ? &g_rbuttonSuppressTick : &g_lbuttonSuppressTick;
    char effectName[64] = "";

    settings_lock();
    TrayClickAction act = resolve_click_action(settings, iconUid, is_right, effectName, sizeof(effectName));
    settings_unlock();

    daemon_log("tray: %s (uID=%u action=%d effect='%s')", is_right ? "WM_RBUTTONUP" : "WM_LBUTTONUP", iconUid, (int)act, effectName);

    if (act == CLICK_ACTION_OPEN_MENU) {
        ULONGLONG downTick = *pSuppress;
        *pSuppress = 0;
        if ((downTick != 0 && (GetTickCount64() - downTick) <= 1500ULL) ||
            flyout_consume_recent_dismiss(250)) {
            flyout_hide();
            daemon_log("tray: %s suppressed reopen after dismiss", is_right ? "WM_RBUTTONUP" : "WM_LBUTTONUP");
            return;
        }
        SetForegroundWindow(hwnd);
        flyout_toggle(hwnd, iconUid);
        PostMessageW(hwnd, WM_NULL, 0, 0);
        return;
    }

    *pSuppress = 0;

    settings_lock();
    act = resolve_click_action(settings, iconUid, is_right, effectName, sizeof(effectName));
    bool changed = false;
    bool apply_color = false;
    bool restore_color = false;
    bool restore_tb = false;
    bool hide_tb = false;

    switch (act) {
        case CLICK_ACTION_TOGGLE_INVERSION:
            if (effectName[0] != '\0') {
                if (settings->is_negative_enabled &&
                    _stricmp(settings->active_color_effect, effectName) == 0) {
                    settings->is_negative_enabled = false;
                    restore_color = true;
                } else {
                    strncpy(settings->active_color_effect, effectName, sizeof(settings->active_color_effect) - 1);
                    settings->active_color_effect[sizeof(settings->active_color_effect) - 1] = '\0';
                    settings->is_negative_enabled = true;
                    apply_color = true;
                }
            } else {
                settings->is_negative_enabled = !settings->is_negative_enabled;
                apply_color = settings->is_negative_enabled;
                restore_color = !settings->is_negative_enabled;
            }
            changed = true;
            break;

        case CLICK_ACTION_TOGGLE_AUTO_MODE:
            settings->auto_mode = (settings->auto_mode == AUTO_MODE_AUTO ? AUTO_MODE_NONE : AUTO_MODE_AUTO);
            if (settings->auto_mode == AUTO_MODE_NONE) {
                restore_tb = true;
            }
            changed = true;
            break;

        case CLICK_ACTION_SET_SHOW_MODE:
            settings->auto_mode = AUTO_MODE_NONE;
            restore_tb = true;
            changed = true;
            break;

        case CLICK_ACTION_SET_HIDE_MODE:
            settings->auto_mode = AUTO_MODE_NONE;
            hide_tb = true;
            changed = true;
            break;

        case CLICK_ACTION_NONE:
        default:
            break;
    }

    MAGCOLOREFFECT eff;
    if (apply_color) {
        mag_get_matrix_for_settings(settings->active_color_effect, settings, &eff);
    }
    settings_unlock();

    if (apply_color || restore_color) {
        if (g_hwnd) PostMessageW(g_hwnd, WM_APP_APPLY_COLOR_EFFECT, 0, 1);
    }
    if (restore_tb) {
        taskbar_engine_restore(true);
    } else if (hide_tb) {
        taskbar_engine_restore(false);
    }

    if (changed) {
        settings_save_locked(settings);
        settings_ui_refresh();
        if (g_hwnd) {
            PostMessageW(g_hwnd, WM_APP_SYNC_TIMER, 0, 0);
        }
    }
}

void tray_on_message(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam, AppSettings *settings) {
    if (g_uTaskbarRestartMsg != 0 && uMsg == g_uTaskbarRestartMsg) {
        /* Explorer restarted: the shell lost every icon. Clear the cached
           configured icons so tray_sync_icons re-adds them, then restore. */
        for (int i = 0; i < MAX_TRAY_ICONS; i++) {
            if (g_iconNids[i].hIcon) DestroyIcon(g_iconNids[i].hIcon);
            memset(&g_iconNids[i], 0, sizeof(NOTIFYICONDATAW));
        }
        tray_init(hwnd, g_hInstance);
        if (settings) tray_sync_icons(settings);
        return;
    }

    if (uMsg == WM_APP_TRAYMSG) {
        UINT iconUid = (UINT)wParam;
        switch (LOWORD(lParam)) {
            case WM_LBUTTONDOWN:
                record_tray_button_down(false);
                break;
            case WM_LBUTTONUP:
                handle_tray_click(hwnd, settings, false, iconUid);
                break;
            case WM_RBUTTONDOWN:
                record_tray_button_down(true);
                break;
            case WM_RBUTTONUP:
                handle_tray_click(hwnd, settings, true, iconUid);
                break;
            case NIN_BALLOONUSERCLICK:
                daemon_log("tray: NIN_BALLOONUSERCLICK -> opening pending update");
                PostMessageW(hwnd, WM_APP_UPDATE_BALLOON_CLICK, 0, 0);
                break;
            default:
                break;
        }
    }
}
