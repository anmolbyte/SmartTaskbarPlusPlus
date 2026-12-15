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
#include "updater.h"

void daemon_log(const char *fmt, ...) {
    (void)fmt;
}
void flyout_update_values(void) {}
void settings_ui_on_brightness_changed(const char *hardware_id, int brightness) {
    (void)hardware_id; (void)brightness;
}
void settings_ui_on_update_done(void) {}
bool tray_show_update_balloon(const wchar_t *title, const wchar_t *message) {
    (void)title; (void)message;
    return true;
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
    settings_copy_str(write_s.skipped_version, sizeof(write_s.skipped_version), "2.3.9");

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
    ASSERT_STR_EQ(read_s.skipped_version, "2.3.9");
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

int test_multimonitor_taskbar_engine(void) {
    printf("[TEST] Multi-monitor taskbar geometry & decision logic...\n");
    RECT pri = { 0, 0, 1920, 1080 };
    RECT sec_upper = { 0, -1080, 1920, 0 };
    RECT sec_right = { 1920, 0, 3840, 1080 };

    TaskbarPosition pos = TASKBAR_POS_TOP;
    bool is_show = false;
    RECT out = { 0 };

    /* Bottom shown & hidden on primary */
    RECT tb_bot_show = { 0, 1032, 1920, 1080 };
    ASSERT_TRUE(taskbar_compute_geometry(&tb_bot_show, &pri, &pos, &is_show, &out));
    ASSERT_TRUE(pos == TASKBAR_POS_BOTTOM && is_show == true && out.top == 1032 && out.bottom == 1080);

    RECT tb_bot_hide = { 0, 1078, 1920, 1118 };
    ASSERT_TRUE(taskbar_compute_geometry(&tb_bot_hide, &pri, &pos, &is_show, &out));
    ASSERT_TRUE(pos == TASKBAR_POS_BOTTOM && is_show == false && out.top == 1040 && out.bottom == 1080);

    /* Top, Left, Right orientations */
    RECT tb_top_hide = { 0, -38, 1920, 2 };
    ASSERT_TRUE(taskbar_compute_geometry(&tb_top_hide, &pri, &pos, &is_show, &out));
    ASSERT_TRUE(pos == TASKBAR_POS_TOP && is_show == false && out.top == 0 && out.bottom == 40);

    RECT tb_left_show = { 0, 0, 64, 1080 };
    ASSERT_TRUE(taskbar_compute_geometry(&tb_left_show, &pri, &pos, &is_show, &out));
    ASSERT_TRUE(pos == TASKBAR_POS_LEFT && is_show == true && out.right == 64);

    RECT tb_right_hide = { 3838, 0, 3878, 1080 };
    ASSERT_TRUE(taskbar_compute_geometry(&tb_right_hide, &sec_right, &pos, &is_show, &out));
    ASSERT_TRUE(pos == TASKBAR_POS_RIGHT && is_show == false && out.left == 3800 && out.right == 3840);

    /* Stacked upper monitor hidden bottom taskbar extending 38px into primary */
    RECT tb_upper_bot_hide = { 0, -2, 1920, 38 };
    ASSERT_TRUE(taskbar_compute_geometry(&tb_upper_bot_hide, &sec_upper, &pos, &is_show, &out));
    ASSERT_TRUE(pos == TASKBAR_POS_BOTTOM && is_show == false && out.top == -40 && out.bottom == 0);

    /* Overhanging shown taskbar (44px visible, 4px past monitor bottom) must remain shown */
    RECT tb_bot_overhang_show = { 0, 1036, 1920, 1084 };
    ASSERT_TRUE(taskbar_compute_geometry(&tb_bot_overhang_show, &pri, &pos, &is_show, &out));
    ASSERT_TRUE(pos == TASKBAR_POS_BOTTOM && is_show == true && out.top == 1032 && out.bottom == 1080);

    /* Invalid zero-size rects rejected */
    RECT bad_rect = { 0, 0, 0, 0 };
    ASSERT_TRUE(!taskbar_compute_geometry(&bad_rect, &pri, &pos, &is_show, &out));

    /* Multi-monitor show/hide coordination decision */
    HMONITOR hMon1 = (HMONITOR)(INT_PTR)0x1001;
    HMONITOR hMon2 = (HMONITOR)(INT_PTR)0x2002;
    TaskbarInfo tbs[2];
    memset(tbs, 0, sizeof(tbs));
    tbs[0].monitor = hMon1;
    tbs[0].is_primary = true;
    tbs[0].is_show = false;
    tbs[1].monitor = hMon2;
    tbs[1].is_primary = false;
    tbs[1].is_show = false;

    /* Secondary clear, primary obscured -> show secondary */
    bool want_show[2] = { false, true };
    bool hover[2] = { false, false };
    TaskbarMultiAction act = taskbar_decide_multi_action(tbs, want_show, hover, 2, hMon1);
    ASSERT_TRUE(act.send_show && !act.send_hide && act.show_monitor == hMon2);

    /* Dispatch latch: sends once, settles on show, does not re-hammer if Explorer auto-hides secondary */
    TaskbarDispatchLatch latch;
    memset(&latch, 0, sizeof(latch));
    ASSERT_TRUE(taskbar_should_dispatch_action(&latch, tbs, want_show, hover, 2, &act, 1000ULL));
    ASSERT_TRUE(!taskbar_should_dispatch_action(&latch, tbs, want_show, hover, 2, &act, 1250ULL));
    tbs[1].is_show = true; /* Explorer showed secondary */
    ASSERT_TRUE(!taskbar_should_dispatch_action(&latch, tbs, want_show, hover, 2, &act, 1500ULL));
    tbs[1].is_show = false; /* Explorer auto-hid secondary later with identical window state -> must not flicker */
    ASSERT_TRUE(!taskbar_should_dispatch_action(&latch, tbs, want_show, hover, 2, &act, 2500ULL));

    /* Unanswered request caps at 1 confirmation retry after 750ms */
    memset(&latch, 0, sizeof(latch));
    ASSERT_TRUE(taskbar_should_dispatch_action(&latch, tbs, want_show, hover, 2, &act, 1000ULL));
    ASSERT_TRUE(taskbar_should_dispatch_action(&latch, tbs, want_show, hover, 2, &act, 1800ULL));
    ASSERT_TRUE(!taskbar_should_dispatch_action(&latch, tbs, want_show, hover, 2, &act, 3000ULL));

    /* Window state change resets latch cleanly */
    bool want_both_hide[2] = { false, false };
    tbs[1].is_show = true;
    act = taskbar_decide_multi_action(tbs, want_both_hide, hover, 2, hMon2);
    ASSERT_TRUE(!act.send_show && act.send_hide);
    ASSERT_TRUE(taskbar_should_dispatch_action(&latch, tbs, want_both_hide, hover, 2, &act, 3100ULL));

    /* Hover transition resets latch cleanly */
    hover[1] = true;
    act = taskbar_decide_multi_action(tbs, want_show, hover, 2, hMon1);
    ASSERT_TRUE(!act.send_show && !act.send_hide);
    ASSERT_TRUE(!taskbar_should_dispatch_action(&latch, tbs, want_show, hover, 2, &act, 3200ULL));
    hover[1] = false;
    tbs[1].is_show = false;
    act = taskbar_decide_multi_action(tbs, want_show, hover, 2, hMon1);
    ASSERT_TRUE(taskbar_should_dispatch_action(&latch, tbs, want_show, hover, 2, &act, 3300ULL));

    /* Secondary currently shown & now obscured, primary hidden -> hide */
    tbs[1].is_show = true;
    want_show[1] = false;
    act = taskbar_decide_multi_action(tbs, want_show, hover, 2, hMon2);
    ASSERT_TRUE(!act.send_show && act.send_hide);

    /* Mouse hovering on secondary -> do nothing (never yank taskbar under cursor) */
    hover[1] = true;
    act = taskbar_decide_multi_action(tbs, want_show, hover, 2, hMon1);
    ASSERT_TRUE(!act.send_show && !act.send_hide);

    /* Both clear, preferred is secondary -> prefer secondary */
    hover[1] = false;
    tbs[0].is_show = true;
    tbs[1].is_show = false;
    want_show[0] = true;
    want_show[1] = true;
    act = taskbar_decide_multi_action(tbs, want_show, hover, 2, hMon2);
    ASSERT_TRUE(act.send_show && !act.send_hide && act.show_monitor == hMon2);

    /* Edge case: empty input */
    act = taskbar_decide_multi_action(NULL, want_show, hover, 0, NULL);
    ASSERT_TRUE(!act.send_show && !act.send_hide);

    printf("  -> PASS\n");
    return 0;
}

int test_updater_semver(void) {
    printf("[TEST] Updater semantic version & prerelease comparison...\n");
    ASSERT_TRUE(!updater_is_newer_version("v2.3.5", "2.3.5"));
    ASSERT_TRUE(updater_is_newer_version("v2.3.5", "2.3.1"));
    ASSERT_TRUE(!updater_is_newer_version("v2.3.1", "2.3.5"));
    ASSERT_TRUE(updater_is_newer_version("v2.3.5.1", "2.3.5"));
    ASSERT_TRUE(!updater_is_newer_version("v2.3.5.0", "2.3.5"));
    ASSERT_TRUE(!updater_is_newer_version("v2.4.0-beta.1", "2.3.5"));
    ASSERT_TRUE(updater_is_newer_version("v2.3.5", "2.3.5-rc1"));
    ASSERT_TRUE(!updater_is_newer_version("", "2.3.5"));
    ASSERT_TRUE(!updater_is_newer_version("invalid", "2.3.5"));
    ASSERT_TRUE(!updater_is_newer_version("v2.3.5", ""));
    printf("  -> PASS\n");
    return 0;
}

int test_ddc_features_and_rules(void) {
    printf("[TEST] Extended DDC/CI features (Contrast, Volume, PowerMode) & scaling...\n");
    /* Scaling roundtrip with non-100 VCP max (e.g., max=255 or max=64 or 0) */
    ASSERT_TRUE(ddc_scale_from_raw(0, 255) == 0);
    ASSERT_TRUE(ddc_scale_from_raw(255, 255) == 100);
    ASSERT_TRUE(ddc_scale_from_raw(32, 64) == 50);
    ASSERT_TRUE(ddc_scale_from_raw(10, 0) == 50); /* div-by-zero guard */
    ASSERT_TRUE(ddc_scale_to_raw(0, 255) == 0);
    ASSERT_TRUE(ddc_scale_to_raw(100, 255) == 255);
    ASSERT_TRUE(ddc_scale_to_raw(-5, 100) == 0);
    ASSERT_TRUE(ddc_scale_to_raw(150, 100) == 100);

    /* Next-value computation & clamping */
    ASSERT_TRUE(ddc_compute_next_value(95, SHORTCUT_INCREASE, 10, 0, 100) == 100);
    ASSERT_TRUE(ddc_compute_next_value(5, SHORTCUT_DECREASE, 10, 0, 100) == 0);
    ASSERT_TRUE(ddc_compute_next_value(80, SHORTCUT_SET_TO, 0, 0, 100) == 0);
    ASSERT_TRUE(ddc_compute_next_value(1, SHORTCUT_SET_TO, 99, 1, 5) == 5);

    /* Save + load roundtrip with Contrast, Volume, PowerMode + Toggle + SetTo 0 */
    AppSettings orig;
    settings_get_default(&orig);
    orig.shortcut_count = 4;

    settings_copy_str(orig.shortcuts[0].id, 64, "r-bri");
    settings_copy_str(orig.shortcuts[0].accelerator, 128, "Ctrl+Alt+Up");
    settings_copy_str(orig.shortcuts[0].target_monitor_id, 128, "ALL");
    orig.shortcuts[0].feature = DDC_FEATURE_BRIGHTNESS;
    orig.shortcuts[0].action = SHORTCUT_INCREASE;
    orig.shortcuts[0].value = 10;
    settings_copy_str(orig.shortcuts[0].unit, 16, "%");
    orig.shortcuts[0].enabled = true;

    settings_copy_str(orig.shortcuts[1].id, 64, "r-con");
    settings_copy_str(orig.shortcuts[1].accelerator, 128, "Ctrl+Alt+Right");
    settings_copy_str(orig.shortcuts[1].target_monitor_id, 128, "MON_EXT");
    orig.shortcuts[1].feature = DDC_FEATURE_CONTRAST;
    orig.shortcuts[1].action = SHORTCUT_SET_TO;
    orig.shortcuts[1].value = 0; /* Edge case: explicit 0 */
    settings_copy_str(orig.shortcuts[1].unit, 16, "%");
    orig.shortcuts[1].enabled = true;

    settings_copy_str(orig.shortcuts[2].id, 64, "r-vol");
    settings_copy_str(orig.shortcuts[2].accelerator, 128, "Ctrl+Alt+Left");
    settings_copy_str(orig.shortcuts[2].target_monitor_id, 128, "MON_EXT");
    orig.shortcuts[2].feature = DDC_FEATURE_VOLUME;
    orig.shortcuts[2].action = SHORTCUT_DECREASE;
    orig.shortcuts[2].value = 5;
    settings_copy_str(orig.shortcuts[2].unit, 16, "%");
    orig.shortcuts[2].enabled = false;

    settings_copy_str(orig.shortcuts[3].id, 64, "r-pwr");
    settings_copy_str(orig.shortcuts[3].accelerator, 128, "Ctrl+Alt+P");
    settings_copy_str(orig.shortcuts[3].target_monitor_id, 128, "MON_EXT");
    orig.shortcuts[3].feature = DDC_FEATURE_POWER_MODE;
    orig.shortcuts[3].action = SHORTCUT_TOGGLE;
    orig.shortcuts[3].value = 4;
    settings_copy_str(orig.shortcuts[3].unit, 16, "");
    orig.shortcuts[3].enabled = true;

    ASSERT_TRUE(settings_save(&orig));
    AppSettings loaded;
    ASSERT_TRUE(settings_load(&loaded));
    ASSERT_TRUE(loaded.shortcut_count == 4);
    ASSERT_TRUE(loaded.shortcuts[0].feature == DDC_FEATURE_BRIGHTNESS);
    ASSERT_TRUE(loaded.shortcuts[1].feature == DDC_FEATURE_CONTRAST);
    ASSERT_TRUE(loaded.shortcuts[1].action == SHORTCUT_SET_TO && loaded.shortcuts[1].value == 0);
    ASSERT_TRUE(loaded.shortcuts[2].feature == DDC_FEATURE_VOLUME && loaded.shortcuts[2].enabled == false);
    ASSERT_TRUE(loaded.shortcuts[3].feature == DDC_FEATURE_POWER_MODE && loaded.shortcuts[3].action == SHORTCUT_TOGGLE);

    /* Legacy JSON omitting Feature defaults to Brightness */
    wchar_t path[MAX_PATH];
    settings_get_path(path, MAX_PATH);
    FILE *f = _wfopen(path, L"wb");
    ASSERT_TRUE(f != NULL);
    fputs("{\"BrightnessShortcuts\":[{\"Id\":\"legacy\",\"Accelerator\":\"Ctrl+Up\",\"TargetMonitorId\":\"ALL\",\"Action\":\"Increase\",\"Value\":10,\"Unit\":\"%\",\"Enabled\":true}]}", f);
    fclose(f);
    ASSERT_TRUE(settings_load(&loaded));
    ASSERT_TRUE(loaded.shortcut_count == 1);
    ASSERT_TRUE(loaded.shortcuts[0].feature == DDC_FEATURE_BRIGHTNESS);
    ASSERT_TRUE(loaded.shortcuts[0].action == SHORTCUT_INCREASE);

    printf("  -> PASS\n");
    return 0;
}

int test_custom_color_matrices(void) {
    printf("[TEST] Custom 5x5 color matrices (JSON, lookup, validation, edge cases)...\n");
    AppSettings s;
    settings_get_default(&s);
    s.custom_matrix_count = 1;
    settings_copy_str(s.custom_matrices[0].name, 64, "WarmAmber");
    memset(s.custom_matrices[0].matrix, 0, sizeof(s.custom_matrices[0].matrix));
    s.custom_matrices[0].matrix[0][0] = 1.0f;
    s.custom_matrices[0].matrix[1][1] = 0.82f;
    s.custom_matrices[0].matrix[2][2] = 0.55f;
    s.custom_matrices[0].matrix[3][3] = 1.0f;
    s.custom_matrices[0].matrix[4][0] = 0.05f;
    s.custom_matrices[0].matrix[4][4] = 1.0f;
    settings_copy_str(s.active_color_effect, 64, "WarmAmber");

    ASSERT_TRUE(settings_save(&s));
    AppSettings loaded;
    ASSERT_TRUE(settings_load(&loaded));
    ASSERT_TRUE(loaded.custom_matrix_count == 1);
    ASSERT_STR_EQ(loaded.custom_matrices[0].name, "WarmAmber");
    ASSERT_STR_EQ(loaded.active_color_effect, "WarmAmber");
    ASSERT_FLOAT_NEAR(loaded.custom_matrices[0].matrix[1][1], 0.82f);
    ASSERT_FLOAT_NEAR(loaded.custom_matrices[0].matrix[2][2], 0.55f);
    ASSERT_FLOAT_NEAR(loaded.custom_matrices[0].matrix[4][0], 0.05f);

    MAGCOLOREFFECT fx;
    mag_get_matrix_for_settings("WarmAmber", &loaded, &fx);
    ASSERT_FLOAT_NEAR(fx.transform[1][1], 0.82f);
    ASSERT_FLOAT_NEAR(fx.transform[2][2], 0.55f);
    ASSERT_FLOAT_NEAR(fx.transform[4][0], 0.05f);

    /* Builtin takes precedence and Unknown falls back to Identity */
    ASSERT_TRUE(mag_is_builtin_effect("Negative"));
    ASSERT_TRUE(!mag_is_builtin_effect("WarmAmber"));
    mag_get_matrix_for_settings("DoesNotExist", &loaded, &fx);
    ASSERT_FLOAT_NEAR(fx.transform[0][0], 1.0f);
    ASSERT_FLOAT_NEAR(fx.transform[4][0], 0.0f);

    /* Flat 25-float matrix array & malformed/builtin-collision rejection */
    wchar_t path[MAX_PATH];
    settings_get_path(path, MAX_PATH);
    FILE *f = _wfopen(path, L"wb");
    ASSERT_TRUE(f != NULL);
    fputs("{\"ActiveColorEffect\":\"FlatCustom\",\"CustomColorMatrices\":["
          "{\"Name\":\"Negative\",\"Matrix\":[1,0,0,0,0, 0,1,0,0,0, 0,0,1,0,0, 0,0,0,1,0, 0,0,0,0,1]},"
          "{\"Name\":\"BadCount\",\"Matrix\":[1,2,3]},"
          "{\"Name\":\"FlatCustom\",\"Matrix\":[0.9,0,0,0,0, 0,0.8,0,0,0, 0,0,0.7,0,0, 0,0,0,1,0, 0,0,0,0,1]}"
          "]}", f);
    fclose(f);
    ASSERT_TRUE(settings_load(&loaded));
    ASSERT_TRUE(loaded.custom_matrix_count == 1);
    ASSERT_STR_EQ(loaded.custom_matrices[0].name, "FlatCustom");
    ASSERT_FLOAT_NEAR(loaded.custom_matrices[0].matrix[0][0], 0.9f);
    ASSERT_FLOAT_NEAR(loaded.custom_matrices[0].matrix[2][2], 0.7f);

    printf("  -> PASS\n");
    return 0;
}

int test_preferences_export_import(void) {
    printf("[TEST] Preferences export & import roundtrip + invalid-file rejection...\n");
    wchar_t temp_dir[MAX_PATH];
    DWORD n = GetTempPathW(MAX_PATH, temp_dir);
    ASSERT_TRUE(n > 0 && n < MAX_PATH - 64);

    wchar_t export_path[MAX_PATH], bad_path[MAX_PATH], empty_path[MAX_PATH], empty_obj_path[MAX_PATH];
    swprintf(export_path, MAX_PATH, L"%lsstpp_unit_export.json", temp_dir);
    swprintf(bad_path, MAX_PATH, L"%lsstpp_unit_bad.json", temp_dir);
    swprintf(empty_path, MAX_PATH, L"%lsstpp_unit_empty.json", temp_dir);
    swprintf(empty_obj_path, MAX_PATH, L"%lsstpp_unit_empty_obj.json", temp_dir);

    AppSettings src;
    settings_get_default(&src);
    src.auto_mode = AUTO_MODE_NONE;
    src.large_screen_threshold = 34.5;
    src.is_negative_enabled = true;
    src.click_action = CLICK_ACTION_TOGGLE_AUTO_MODE;
    src.use_points_for_brightness = true;
    src.custom_matrix_count = 1;
    settings_copy_str(src.custom_matrices[0].name, 64, "ExportedFX");
    src.custom_matrices[0].matrix[0][0] = 0.5f;
    src.custom_matrices[0].matrix[1][1] = 0.5f;
    src.custom_matrices[0].matrix[2][2] = 0.5f;
    src.custom_matrices[0].matrix[3][3] = 1.0f;
    src.custom_matrices[0].matrix[4][4] = 1.0f;
    settings_copy_str(src.active_color_effect, 64, "ExportedFX");
    src.shortcut_count = 1;
    settings_copy_str(src.shortcuts[0].id, 64, "exp-1");
    settings_copy_str(src.shortcuts[0].accelerator, 128, "Ctrl+Alt+V");
    settings_copy_str(src.shortcuts[0].target_monitor_id, 128, "ALL");
    src.shortcuts[0].feature = DDC_FEATURE_VOLUME;
    src.shortcuts[0].action = SHORTCUT_INCREASE;
    src.shortcuts[0].value = 8;
    settings_copy_str(src.shortcuts[0].unit, 16, "pts");
    src.shortcuts[0].enabled = true;

    ASSERT_TRUE(settings_export_to_file(&src, export_path));

    AppSettings imported;
    char err[256];
    ASSERT_TRUE(settings_import_from_file(export_path, &imported, err, sizeof(err)));
    ASSERT_TRUE(imported.auto_mode == AUTO_MODE_NONE);
    ASSERT_TRUE(imported.is_negative_enabled == true);
    ASSERT_TRUE(imported.click_action == CLICK_ACTION_TOGGLE_AUTO_MODE);
    ASSERT_TRUE(imported.use_points_for_brightness == true);
    ASSERT_TRUE(imported.custom_matrix_count == 1);
    ASSERT_STR_EQ(imported.custom_matrices[0].name, "ExportedFX");
    ASSERT_STR_EQ(imported.active_color_effect, "ExportedFX");
    ASSERT_TRUE(imported.shortcut_count == 1 && imported.shortcuts[0].feature == DDC_FEATURE_VOLUME);

    /* Reject unrelated valid JSON */
    FILE *f = _wfopen(bad_path, L"wb");
    ASSERT_TRUE(f != NULL);
    fputs("{\"unrelated_key\": 123}", f);
    fclose(f);
    ASSERT_TRUE(!settings_import_from_file(bad_path, &imported, err, sizeof(err)));

    /* Reject empty object JSON */
    f = _wfopen(empty_obj_path, L"wb");
    ASSERT_TRUE(f != NULL);
    fputs("{}", f);
    fclose(f);
    ASSERT_TRUE(!settings_import_from_file(empty_obj_path, &imported, err, sizeof(err)));

    /* Reject empty file and missing file */
    f = _wfopen(empty_path, L"wb");
    ASSERT_TRUE(f != NULL);
    fclose(f);
    ASSERT_TRUE(!settings_import_from_file(empty_path, &imported, err, sizeof(err)));

    wchar_t missing_path[MAX_PATH];
    swprintf(missing_path, MAX_PATH, L"%lsstpp_unit_does_not_exist_999.json", temp_dir);
    ASSERT_TRUE(!settings_import_from_file(missing_path, &imported, err, sizeof(err)));

    DeleteFileW(export_path);
    DeleteFileW(bad_path);
    DeleteFileW(empty_path);
    DeleteFileW(empty_obj_path);
    printf("  -> PASS\n");
    return 0;
}

int main(void) {
    printf("===========================================\n");
    printf("SmartTaskbar++ Unit Tests\n");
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
    res |= test_multimonitor_taskbar_engine();
    res |= test_updater_semver();
    res |= test_ddc_features_and_rules();
    res |= test_custom_color_matrices();
    res |= test_preferences_export_import();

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
