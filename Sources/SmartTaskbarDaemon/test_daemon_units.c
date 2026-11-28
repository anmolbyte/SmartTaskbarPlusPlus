#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <assert.h>
#include <stdbool.h>
#include <math.h>
#include <string.h>
#include "json_util.h"
#include "settings.h"
#include "magnification_effect.h"
#include "taskbar_engine.h"
#include "hotkeys.h"
#include "brightness.h"

void daemon_log(const char *fmt, ...) {
    (void)fmt;
}
void flyout_update_values(void) {}
void settings_ui_on_brightness_changed(const char *hardware_id, int brightness) {
    (void)hardware_id; (void)brightness;
}

#define ASSERT_TRUE(x) do { if (!(x)) { printf("[FAIL] Line %d: Assertion '%s' failed.\n", __LINE__, #x); return 1; } } while(0)
#define ASSERT_STR_EQ(a, b) do { if (strcmp((a), (b)) != 0) { printf("[FAIL] Line %d: Expected '%s', got '%s'\n", __LINE__, (b), (a)); return 1; } } while(0)
#define ASSERT_FLOAT_NEAR(a, b) do { if (fabsf((a) - (b)) > 0.0001f) { printf("[FAIL] Line %d: Expected %f, got %f\n", __LINE__, (double)(b), (double)(a)); return 1; } } while(0)

int test_settings_defaults(void) {
    printf("[TEST] Settings defaults...\n");
    AppSettings s;
    settings_get_default(&s);
    ASSERT_TRUE(s.auto_mode == AUTO_MODE_AUTO);
    ASSERT_TRUE(s.show_taskbar_when_exit == true);
    ASSERT_TRUE(s.hide_taskbar_when_fullscreen == true);
    ASSERT_TRUE(s.is_negative_enabled == false);
    ASSERT_STR_EQ(s.active_color_effect, "Negative");
    ASSERT_TRUE(s.click_action == CLICK_ACTION_TOGGLE_INVERSION);
    ASSERT_TRUE(s.check_for_updates == true);
    ASSERT_TRUE(s.update_frequency == UPDATE_FREQ_DAY);
    printf("  -> PASS\n");
    return 0;
}

int test_json_parser_roundtrip(void) {
    printf("[TEST] JSON DOM parsing (escapes, unicode \\u002B, nested objects)...\n");
    const char *sample =
        "{\n"
        "  \"AutoModeType\": \"None\",\n"
        "  \"BrightnessShortcuts\": [\n"
        "    {\"Id\":\"1\",\"Accelerator\":\"Ctrl\\u002BAlt\\u002BDown\",\"TargetMonitorId\":\"MON_123\",\"Action\":\"Decrease\",\"Value\":10,\"Unit\":\"pts\",\"Enabled\":true}\n"
        "  ],\n"
        "  \"KnownMonitors\": [\n"
        "    {\"HardwareId\":\"MON_123\",\"DeviceName\":\"\\\\\\\\.\\\\DISPLAY1\",\"Nickname\":\"fourk24\",\"IsInternal\":false}\n"
        "  ]\n"
        "}";
    JsonValue *root = json_parse(sample);
    ASSERT_TRUE(root != NULL);
    ASSERT_STR_EQ(json_get_string_member(root, "AutoModeType", ""), "None");
    JsonValue *arr = json_object_get(root, "BrightnessShortcuts");
    ASSERT_TRUE(arr && arr->type == JSON_ARRAY && arr->u.arr.count == 1);
    ASSERT_STR_EQ(json_get_string_member(arr->u.arr.items[0], "Accelerator", ""), "Ctrl+Alt+Down");
    JsonValue *km = json_object_get(root, "KnownMonitors");
    ASSERT_TRUE(km && km->type == JSON_ARRAY && km->u.arr.count == 1);
    ASSERT_STR_EQ(json_get_string_member(km->u.arr.items[0], "DeviceName", ""), "\\\\.\\DISPLAY1");

    char *ser = json_serialize(root, true);
    ASSERT_TRUE(ser != NULL);
    JsonValue *root2 = json_parse(ser);
    ASSERT_TRUE(root2 != NULL);
    JsonValue *km2 = json_object_get(root2, "KnownMonitors");
    ASSERT_STR_EQ(json_get_string_member(km2->u.arr.items[0], "Nickname", ""), "fourk24");
    free(ser);
    json_free(root);
    json_free(root2);
    printf("  -> PASS\n");
    return 0;
}

int test_hotkey_accelerator_parser(void) {
    printf("[TEST] Hotkey accelerator parser...\n");
    UINT mods = 0, vk = 0;

    ASSERT_TRUE(hotkeys_parse_accelerator("Ctrl+Alt+Down", &mods, &vk));
    ASSERT_TRUE((mods & (MOD_CONTROL | MOD_ALT)) == (MOD_CONTROL | MOD_ALT));
    ASSERT_TRUE(vk == VK_DOWN);

    ASSERT_TRUE(hotkeys_parse_accelerator("Ctrl\\u002BAlt\\u002BRight", &mods, &vk));
    ASSERT_TRUE((mods & (MOD_CONTROL | MOD_ALT)) == (MOD_CONTROL | MOD_ALT));
    ASSERT_TRUE(vk == VK_RIGHT);

    ASSERT_TRUE(hotkeys_parse_accelerator("Ctrl+Shift+numadd", &mods, &vk));
    ASSERT_TRUE((mods & (MOD_CONTROL | MOD_SHIFT)) == (MOD_CONTROL | MOD_SHIFT));
    ASSERT_TRUE(vk == VK_ADD);

    ASSERT_TRUE(hotkeys_parse_accelerator("Alt+F12", &mods, &vk));
    ASSERT_TRUE((mods & MOD_ALT) == MOD_ALT && vk == VK_F12);

    ASSERT_TRUE(hotkeys_parse_accelerator("Ctrl+;", &mods, &vk));
    ASSERT_TRUE(vk == VK_OEM_1);

    ASSERT_TRUE(!hotkeys_parse_accelerator("Ctrl+Alt", &mods, &vk)); /* modifier only */
    ASSERT_TRUE(!hotkeys_parse_accelerator("", &mods, &vk));
    printf("  -> PASS\n");
    return 0;
}

int test_settings_save_and_load(void) {
    printf("[TEST] Full Settings save & load roundtrip (shortcuts + known monitors)...\n");
    AppSettings write_s;
    settings_get_default(&write_s);
    write_s.auto_mode = AUTO_MODE_NONE;
    write_s.hide_taskbar_when_fullscreen = false;
    write_s.is_negative_enabled = true;
    snprintf(write_s.active_color_effect, sizeof(write_s.active_color_effect), "NegativeRed");
    write_s.click_action = CLICK_ACTION_TOGGLE_AUTO_MODE;
    write_s.large_screen_threshold = 27.5;
    write_s.use_points_for_brightness = true;
    write_s.update_frequency = UPDATE_FREQ_WEEK;

    write_s.shortcut_count = 1;
    snprintf(write_s.shortcuts[0].id, 64, "test-rule-1");
    snprintf(write_s.shortcuts[0].accelerator, 128, "Ctrl+Alt+Up");
    snprintf(write_s.shortcuts[0].target_monitor_id, 128, "MON_ABC");
    write_s.shortcuts[0].action = SHORTCUT_SET_TO;
    write_s.shortcuts[0].value = 75;
    snprintf(write_s.shortcuts[0].unit, 16, "pts");
    write_s.shortcuts[0].enabled = true;

    write_s.known_monitor_count = 1;
    snprintf(write_s.known_monitors[0].hardware_id, 128, "MON_ABC");
    snprintf(write_s.known_monitors[0].device_name, 256, "\\\\.\\DISPLAY1");
    snprintf(write_s.known_monitors[0].system_model_name, 128, "DELL U2718Q");
    snprintf(write_s.known_monitors[0].nickname, 64, "fourk24");
    write_s.known_monitors[0].is_internal = false;

    ASSERT_TRUE(settings_save(&write_s));

    AppSettings read_s;
    ASSERT_TRUE(settings_load(&read_s));

    ASSERT_TRUE(read_s.auto_mode == AUTO_MODE_NONE);
    ASSERT_TRUE(read_s.hide_taskbar_when_fullscreen == false);
    ASSERT_TRUE(read_s.is_negative_enabled == true);
    ASSERT_STR_EQ(read_s.active_color_effect, "NegativeRed");
    ASSERT_TRUE(read_s.click_action == CLICK_ACTION_TOGGLE_AUTO_MODE);
    ASSERT_TRUE(fabs(read_s.large_screen_threshold - 27.5) < 0.1);
    ASSERT_TRUE(read_s.use_points_for_brightness == true);
    ASSERT_TRUE(read_s.update_frequency == UPDATE_FREQ_WEEK);
    ASSERT_TRUE(read_s.shortcut_count == 1);
    ASSERT_STR_EQ(read_s.shortcuts[0].accelerator, "Ctrl+Alt+Up");
    ASSERT_TRUE(read_s.shortcuts[0].action == SHORTCUT_SET_TO && read_s.shortcuts[0].value == 75);
    ASSERT_TRUE(read_s.known_monitor_count == 1);
    ASSERT_STR_EQ(read_s.known_monitors[0].nickname, "fourk24");
    ASSERT_STR_EQ(read_s.known_monitors[0].device_name, "\\\\.\\DISPLAY1");

    printf("  -> PASS\n");
    return 0;
}

int test_magnification_matrices(void) {
    printf("[TEST] Magnification matrix computations...\n");
    MAGCOLOREFFECT eff;

    mag_get_matrix_by_name("Identity", &eff);
    for (int i = 0; i < 5; i++) {
        for (int j = 0; j < 5; j++) {
            ASSERT_FLOAT_NEAR(eff.transform[i][j], (i == j ? 1.0f : 0.0f));
        }
    }

    mag_get_matrix_by_name("Negative", &eff);
    ASSERT_FLOAT_NEAR(eff.transform[0][0], -1.0f);
    ASSERT_FLOAT_NEAR(eff.transform[4][0], 1.0f);

    mag_get_matrix_by_name("GrayScale", &eff);
    ASSERT_FLOAT_NEAR(eff.transform[0][0], 0.3f);

    mag_get_matrix_by_name("NegativeHueShift180Variation1", &eff);
    ASSERT_FLOAT_NEAR(eff.transform[0][0], 1.0f);
    ASSERT_FLOAT_NEAR(eff.transform[0][1], -1.0f);

    mag_get_matrix_by_name("NegativeHueShift180Variation3", &eff);
    ASSERT_FLOAT_NEAR(eff.transform[0][0], 1.089508f);

    printf("  -> PASS\n");
    return 0;
}

int test_settings_reload_event(void) {
    printf("[TEST] Settings reload event signaling (Daemon and UI channels)...\n");
    HANDLE hDaemonEvent = CreateEventW(NULL, FALSE, FALSE, SETTINGS_RELOAD_EVENT_NAME);
    ASSERT_TRUE(hDaemonEvent != NULL);
    HANDLE hUIEvent = CreateEventW(NULL, FALSE, FALSE, SETTINGS_UI_RELOAD_EVENT_NAME);
    ASSERT_TRUE(hUIEvent != NULL);

    ResetEvent(hDaemonEvent);
    ResetEvent(hUIEvent);

    settings_signal_daemon_reload();
    ASSERT_TRUE(WaitForSingleObject(hDaemonEvent, 100) == WAIT_OBJECT_0);
    ASSERT_TRUE(WaitForSingleObject(hUIEvent, 0) == WAIT_TIMEOUT);

    settings_signal_ui_reload();
    ASSERT_TRUE(WaitForSingleObject(hUIEvent, 100) == WAIT_OBJECT_0);
    ASSERT_TRUE(WaitForSingleObject(hDaemonEvent, 0) == WAIT_TIMEOUT);

    settings_signal_reload();
    ASSERT_TRUE(WaitForSingleObject(hDaemonEvent, 100) == WAIT_OBJECT_0);
    ASSERT_TRUE(WaitForSingleObject(hUIEvent, 100) == WAIT_OBJECT_0);

    CloseHandle(hDaemonEvent);
    CloseHandle(hUIEvent);
    printf("  -> PASS\n");
    return 0;
}

int test_empty_json_handling(void) {
    printf("[TEST] Edge Case: Saving into empty JSON object '{}'...\n");
    wchar_t path[MAX_PATH];
    settings_get_path(path, MAX_PATH);

    FILE *f = _wfopen(path, L"wb");
    ASSERT_TRUE(f != NULL);
    fputs("{}", f);
    fclose(f);

    AppSettings s;
    settings_get_default(&s);
    s.auto_mode = AUTO_MODE_AUTO;
    s.is_negative_enabled = true;
    ASSERT_TRUE(settings_save(&s));

    AppSettings loaded;
    ASSERT_TRUE(settings_load(&loaded));
    ASSERT_TRUE(loaded.is_negative_enabled == true);
    ASSERT_TRUE(loaded.auto_mode == AUTO_MODE_AUTO);
    printf("  -> PASS\n");
    return 0;
}

int test_corrupted_json_fallback(void) {
    printf("[TEST] Edge Case: Loading malformed / corrupted JSON falls back to defaults...\n");
    wchar_t path[MAX_PATH];
    settings_get_path(path, MAX_PATH);

    FILE *f = _wfopen(path, L"wb");
    ASSERT_TRUE(f != NULL);
    fputs("<<corrupted random binary data \x01\x02\xFF>>", f);
    fclose(f);

    AppSettings loaded;
    ASSERT_TRUE(!settings_load(&loaded));
    ASSERT_TRUE(loaded.auto_mode == AUTO_MODE_AUTO);
    ASSERT_TRUE(loaded.is_negative_enabled == false);
    ASSERT_STR_EQ(loaded.active_color_effect, "Negative");
    printf("  -> PASS\n");
    return 0;
}

int main(void) {
    printf("===========================================\n");
    printf("SmartTaskbar++ Pure Win32 Unit Tests\n");
    printf("===========================================\n\n");

    wchar_t path[MAX_PATH], bak[MAX_PATH];
    settings_get_path(path, MAX_PATH);
    swprintf(bak, MAX_PATH, L"%ls.unittest.bak", path);
    BOOL had_orig = CopyFileW(path, bak, FALSE);

    int res = 0;
    res |= test_settings_defaults();
    res |= test_json_parser_roundtrip();
    res |= test_hotkey_accelerator_parser();
    res |= test_magnification_matrices();
    res |= test_settings_reload_event();
    res |= test_settings_save_and_load();
    res |= test_empty_json_handling();
    res |= test_corrupted_json_fallback();

    if (had_orig) {
        MoveFileExW(bak, path, MOVEFILE_REPLACE_EXISTING);
    }

    if (res == 0) {
        printf("\n[ALL TESTS PASSED SUCCESSFULLY!]\n");
    } else {
        printf("\n[SOME TESTS FAILED!]\n");
    }
    return res;
}
