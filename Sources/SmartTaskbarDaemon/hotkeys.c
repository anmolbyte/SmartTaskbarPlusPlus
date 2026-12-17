#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdbool.h>
#include "hotkeys.h"
#include "brightness.h"

void daemon_log(const char *fmt, ...);

static HWND g_hwnd = NULL;
static AppSettings *g_settings = NULL;
static bool g_suspended = false;

static struct {
    int id;
    int rule_index;
} g_regMap[MAX_SHORTCUT_RULES];
static int g_regCount = 0;

bool hotkeys_is_modifier_vk(UINT vk) {
    return vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL ||
           vk == VK_MENU    || vk == VK_LMENU    || vk == VK_RMENU    ||
           vk == VK_SHIFT   || vk == VK_LSHIFT   || vk == VK_RSHIFT   ||
           vk == VK_LWIN    || vk == VK_RWIN;
}

bool hotkeys_vk_to_name(UINT vk, char *out_name, size_t max_len) {
    if (!out_name || max_len == 0) return false;
    out_name[0] = '\0';

    const char *fixed = NULL;
    switch (vk) {
        case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL: fixed = "Ctrl"; break;
        case VK_MENU:    case VK_LMENU:    case VK_RMENU:    fixed = "Alt"; break;
        case VK_SHIFT:   case VK_LSHIFT:   case VK_RSHIFT:   fixed = "Shift"; break;
        case VK_LWIN:    case VK_RWIN:                       fixed = "Super"; break;
        case VK_LEFT:    fixed = "Left"; break;
        case VK_UP:      fixed = "Up"; break;
        case VK_RIGHT:   fixed = "Right"; break;
        case VK_DOWN:    fixed = "Down"; break;
        case VK_PRIOR:   fixed = "PageUp"; break;
        case VK_NEXT:    fixed = "PageDown"; break;
        case VK_END:     fixed = "End"; break;
        case VK_HOME:    fixed = "Home"; break;
        case VK_INSERT:  fixed = "Insert"; break;
        case VK_DELETE:  fixed = "Delete"; break;
        case VK_SPACE:   fixed = "Space"; break;
        case VK_BACK:    fixed = "Backspace"; break;
        case VK_TAB:     fixed = "Tab"; break;
        case VK_RETURN:  fixed = "Enter"; break;
        case VK_ESCAPE:  fixed = "Escape"; break;
        case VK_NUMPAD0: fixed = "num0"; break;
        case VK_NUMPAD1: fixed = "num1"; break;
        case VK_NUMPAD2: fixed = "num2"; break;
        case VK_NUMPAD3: fixed = "num3"; break;
        case VK_NUMPAD4: fixed = "num4"; break;
        case VK_NUMPAD5: fixed = "num5"; break;
        case VK_NUMPAD6: fixed = "num6"; break;
        case VK_NUMPAD7: fixed = "num7"; break;
        case VK_NUMPAD8: fixed = "num8"; break;
        case VK_NUMPAD9: fixed = "num9"; break;
        case VK_MULTIPLY: fixed = "nummult"; break;
        case VK_ADD:      fixed = "numadd"; break;
        case VK_SUBTRACT: fixed = "numsub"; break;
        case VK_DECIMAL:  fixed = "numdec"; break;
        case VK_DIVIDE:   fixed = "numdiv"; break;
        case VK_OEM_1:      fixed = ";"; break;
        case VK_OEM_PLUS:   fixed = "Plus"; break;
        case VK_OEM_COMMA:  fixed = ","; break;
        case VK_OEM_MINUS:  fixed = "Minus"; break;
        case VK_OEM_PERIOD: fixed = "."; break;
        case VK_OEM_2:      fixed = "/"; break;
        case VK_OEM_3:      fixed = "`"; break;
        case VK_OEM_4:      fixed = "["; break;
        case VK_OEM_5:      fixed = "\\"; break;
        case VK_OEM_6:      fixed = "]"; break;
        case VK_OEM_7:      fixed = "'"; break;
        default: break;
    }

    if (fixed) {
        strncpy(out_name, fixed, max_len - 1);
        out_name[max_len - 1] = '\0';
        return true;
    }

    if (vk >= VK_F1 && vk <= VK_F24) {
        snprintf(out_name, max_len, "F%u", vk - VK_F1 + 1);
        return true;
    }
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) {
        snprintf(out_name, max_len, "%c", (char)vk);
        return true;
    }
    return false;
}

static uint32_t parse_virtual_key(const char *key) {
    if (!key || !*key) return 0;

    if (_stricmp(key, "RIGHT") == 0) return VK_RIGHT;
    if (_stricmp(key, "LEFT") == 0) return VK_LEFT;
    if (_stricmp(key, "UP") == 0) return VK_UP;
    if (_stricmp(key, "DOWN") == 0) return VK_DOWN;
    if (_stricmp(key, "PAGEUP") == 0 || _stricmp(key, "PRIOR") == 0) return VK_PRIOR;
    if (_stricmp(key, "PAGEDOWN") == 0 || _stricmp(key, "NEXT") == 0) return VK_NEXT;
    if (_stricmp(key, "HOME") == 0) return VK_HOME;
    if (_stricmp(key, "END") == 0) return VK_END;
    if (_stricmp(key, "SPACE") == 0) return VK_SPACE;
    if (_stricmp(key, "ENTER") == 0 || _stricmp(key, "RETURN") == 0) return VK_RETURN;
    if (_stricmp(key, "ESC") == 0 || _stricmp(key, "ESCAPE") == 0) return VK_ESCAPE;
    if (_stricmp(key, "TAB") == 0) return VK_TAB;
    if (_stricmp(key, "BACK") == 0 || _stricmp(key, "BACKSPACE") == 0) return VK_BACK;
    if (_stricmp(key, "INSERT") == 0) return VK_INSERT;
    if (_stricmp(key, "DELETE") == 0) return VK_DELETE;
    if (_stricmp(key, "PLUS") == 0 || strcmp(key, "+") == 0 || strcmp(key, "=") == 0) return VK_OEM_PLUS;
    if (_stricmp(key, "MINUS") == 0 || strcmp(key, "-") == 0) return VK_OEM_MINUS;
    if (strcmp(key, ";") == 0) return VK_OEM_1;
    if (strcmp(key, ",") == 0) return VK_OEM_COMMA;
    if (strcmp(key, ".") == 0) return VK_OEM_PERIOD;
    if (strcmp(key, "/") == 0) return VK_OEM_2;
    if (strcmp(key, "`") == 0 || strcmp(key, "~") == 0) return VK_OEM_3;
    if (strcmp(key, "[") == 0) return VK_OEM_4;
    if (strcmp(key, "\\") == 0) return VK_OEM_5;
    if (strcmp(key, "]") == 0) return VK_OEM_6;
    if (strcmp(key, "'") == 0) return VK_OEM_7;

    if (_stricmp(key, "NUM0") == 0) return VK_NUMPAD0;
    if (_stricmp(key, "NUM1") == 0) return VK_NUMPAD1;
    if (_stricmp(key, "NUM2") == 0) return VK_NUMPAD2;
    if (_stricmp(key, "NUM3") == 0) return VK_NUMPAD3;
    if (_stricmp(key, "NUM4") == 0) return VK_NUMPAD4;
    if (_stricmp(key, "NUM5") == 0) return VK_NUMPAD5;
    if (_stricmp(key, "NUM6") == 0) return VK_NUMPAD6;
    if (_stricmp(key, "NUM7") == 0) return VK_NUMPAD7;
    if (_stricmp(key, "NUM8") == 0) return VK_NUMPAD8;
    if (_stricmp(key, "NUM9") == 0) return VK_NUMPAD9;
    if (_stricmp(key, "NUMMULT") == 0) return VK_MULTIPLY;
    if (_stricmp(key, "NUMADD") == 0) return VK_ADD;
    if (_stricmp(key, "NUMSUB") == 0) return VK_SUBTRACT;
    if (_stricmp(key, "NUMDEC") == 0) return VK_DECIMAL;
    if (_stricmp(key, "NUMDIV") == 0) return VK_DIVIDE;

    if ((key[0] == 'f' || key[0] == 'F') && isdigit((unsigned char)key[1])) {
        const char *p = key + 1;
        int fnum = 0;
        while (*p) {
            if (!isdigit((unsigned char)*p)) { fnum = 0; break; }
            fnum = fnum * 10 + (*p - '0');
            if (fnum > 24) { fnum = 0; break; }
            p++;
        }
        if (fnum >= 1 && fnum <= 24) {
            return VK_F1 + (uint32_t)(fnum - 1);
        }
    }

    if (strlen(key) == 1) {
        char c = (char)toupper((unsigned char)key[0]);
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) {
            return (uint32_t)c;
        }
    }

    return 0;
}

static bool parse_modifier_token(const char *token, UINT *io_mods) {
    if (!token || !*token || !io_mods) return false;
    if (_stricmp(token, "Ctrl") == 0 || _stricmp(token, "Control") == 0 ||
        _stricmp(token, "CommandOrControl") == 0) {
        *io_mods |= MOD_CONTROL;
        return true;
    }
    if (_stricmp(token, "Alt") == 0 || _stricmp(token, "Menu") == 0) {
        *io_mods |= MOD_ALT;
        return true;
    }
    if (_stricmp(token, "Shift") == 0) {
        *io_mods |= MOD_SHIFT;
        return true;
    }
    if (_stricmp(token, "Win") == 0 || _stricmp(token, "Super") == 0 || _stricmp(token, "Meta") == 0) {
        *io_mods |= MOD_WIN;
        return true;
    }
    return false;
}

bool hotkeys_parse_accelerator(const char *accel, UINT *out_modifiers, UINT *out_vk) {
    if (!accel || !*accel || !out_modifiers || !out_vk) return false;

    char decoded[128];
    size_t d = 0;
    for (size_t s = 0; accel[s] && d + 1 < sizeof(decoded); s++) {
        if (accel[s] == '\\' && (accel[s + 1] == 'u' || accel[s + 1] == 'U') &&
            accel[s + 2] == '0' && accel[s + 3] == '0' && accel[s + 4] == '2' &&
            (accel[s + 5] == 'b' || accel[s + 5] == 'B')) {
            decoded[d++] = '+';
            s += 5;
        } else {
            decoded[d++] = accel[s];
        }
    }
    decoded[d] = '\0';

    UINT mods = MOD_NOREPEAT;
    UINT vk = 0;
    const char *p = decoded;

    while (*p) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;

        char token[64];
        size_t tlen = 0;

        if (*p == '+') {
            /* Literal '+' key (e.g. "Ctrl++") */
            token[tlen++] = '+';
            p++;
            while (*p == ' ' || *p == '\t') p++;
            if (*p == '+') p++;
        } else {
            while (*p && *p != '+') {
                if (tlen + 1 < sizeof(token)) token[tlen++] = *p;
                p++;
            }
            while (tlen > 0 && (token[tlen - 1] == ' ' || token[tlen - 1] == '\t')) {
                tlen--;
            }
            if (*p == '+') p++;
        }
        token[tlen] = '\0';
        if (tlen == 0) continue;

        if (parse_modifier_token(token, &mods)) {
            continue;
        } else {
            if (vk != 0) return false; /* Reject multiple primary keys */
            vk = parse_virtual_key(token);
            if (vk == 0) return false; /* Reject unknown key token */
        }
    }

    if (vk == 0 || (mods & (MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_WIN)) == 0) return false;
    *out_modifiers = mods;
    *out_vk = vk;
    return true;
}

static void unregister_all_hotkeys(void) {
    if (!g_hwnd) return;
    for (int i = 0; i < g_regCount; i++) {
        UnregisterHotKey(g_hwnd, g_regMap[i].id);
    }
    g_regCount = 0;
}

void hotkeys_init(HWND hwnd, AppSettings *settings) {
    g_hwnd = hwnd;
    g_settings = settings;
    g_suspended = false;
    hotkeys_reload();
}

void hotkeys_cleanup(void) {
    unregister_all_hotkeys();
    g_hwnd = NULL;
    g_settings = NULL;
}

void hotkeys_suspend(bool pause) {
    if (g_suspended == pause) return;
    g_suspended = pause;
    if (pause) {
        unregister_all_hotkeys();
    } else {
        hotkeys_reload();
    }
}

void hotkeys_reload(void) {
    unregister_all_hotkeys();
    if (!g_settings) return;
    if (!g_hwnd || g_suspended) {
        settings_lock();
        for (int i = 0; i < g_settings->shortcut_count && i < MAX_SHORTCUT_RULES; i++) {
            g_settings->shortcuts[i].is_registered = false;
        }
        settings_unlock();
        return;
    }

    settings_lock();
    for (int i = 0; i < g_settings->shortcut_count && i < MAX_SHORTCUT_RULES; i++) {
        BrightnessShortcutRule *r = &g_settings->shortcuts[i];
        r->is_registered = false;
        r->is_valid = false;
        if (!r->enabled) continue;

        UINT mods = 0, vk = 0;
        if (r->accelerator[0]) {
            r->is_valid = hotkeys_parse_accelerator(r->accelerator, &mods, &vk);
        } else if (r->key[0] && _stricmp(r->key, "None") != 0) {
            mods = MOD_NOREPEAT;
            char mcopy[128];
            settings_copy_str(mcopy, sizeof(mcopy), r->modifiers);
            char *ctx = NULL;
            char *tok = strtok_s(mcopy, ",+ |\t", &ctx);
            while (tok) {
                parse_modifier_token(tok, &mods);
                tok = strtok_s(NULL, ",+ |\t", &ctx);
            }
            vk = parse_virtual_key(r->key);
            r->is_valid = (vk != 0 && (mods & (MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_WIN)) != 0);
        }

        if (r->is_valid) {
            int id = 0x9000 + i;
            if (RegisterHotKey(g_hwnd, id, mods, vk)) {
                r->is_registered = true;
                g_regMap[g_regCount].id = id;
                g_regMap[g_regCount].rule_index = i;
                g_regCount++;
                daemon_log("hotkeys: registered id=0x%X accel='%s' vk=0x%X mods=0x%X feat=%d action=%d val=%d target='%s'",
                           id, r->accelerator, vk, mods, (int)r->feature, (int)r->action, r->value, r->target_monitor_id);
            } else {
                daemon_log("hotkeys: FAILED RegisterHotKey accel='%s' vk=0x%X mods=0x%X err=%lu",
                           r->accelerator, vk, mods, GetLastError());
            }
        }
    }
    settings_unlock();
}

void hotkeys_handle_message(WPARAM wParam, LPARAM lParam) {
    (void)lParam;
    if (!g_settings) return;
    int id = (int)wParam;
    bool matched = false;
    char target_id[128] = "";
    int feature = 0;
    int action = 0;
    int value = 0;

    settings_lock();
    for (int i = 0; i < g_regCount; i++) {
        if (g_regMap[i].id == id) {
            int idx = g_regMap[i].rule_index;
            if (idx >= 0 && idx < g_settings->shortcut_count && g_settings->shortcuts[idx].is_registered) {
                strncpy(target_id, g_settings->shortcuts[idx].target_monitor_id, sizeof(target_id) - 1);
                feature = (int)g_settings->shortcuts[idx].feature;
                action = (int)g_settings->shortcuts[idx].action;
                value = g_settings->shortcuts[idx].value;
                matched = true;
            }
            break;
        }
    }
    settings_unlock();

    if (matched) {
        daemon_log("hotkeys_handle_message: matched id=0x%X -> feat=%d action=%d val=%d target='%s'",
                   id, feature, action, value, target_id);
        brightness_adjust_feature(target_id, feature, action, value);
    } else {
        daemon_log("hotkeys_handle_message: unmatched id=0x%X (regCount=%d)", id, g_regCount);
    }
}
