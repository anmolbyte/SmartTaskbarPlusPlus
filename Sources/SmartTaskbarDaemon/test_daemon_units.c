#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <assert.h>
#include <stdbool.h>
#include <math.h>
#include <string.h>
#include <locale.h>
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
void daemon_log_error(const char *fmt, ...) {
    (void)fmt;
}
void flyout_update_values(void) {}
void settings_ui_on_brightness_changed(const char *hardware_id, int brightness) {
    (void)hardware_id; (void)brightness;
}
void settings_ui_on_update_done(void) {}
int settings_ui_get_active_tab(void) { return 7; }
void daemon_refresh_update_badge(void) {}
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
    ASSERT_TRUE(s.smooth_transitions == false);
    ASSERT_TRUE(s.smooth_transition_ms == 400);
    ASSERT_TRUE(s.auto_mode == AUTO_MODE_AUTO);
    ASSERT_TRUE(s.show_taskbar_when_exit == true);
    ASSERT_TRUE(s.hide_taskbar_when_fullscreen == true);
    ASSERT_TRUE(s.is_negative_enabled == false);
    ASSERT_STR_EQ(s.active_color_effect, "Negative");
    ASSERT_TRUE(s.click_action == CLICK_ACTION_TOGGLE_INVERSION);
    ASSERT_TRUE(s.right_click_action == CLICK_ACTION_OPEN_MENU);
    ASSERT_TRUE(s.check_for_updates == true);
    ASSERT_TRUE(s.show_update_notification == true);
    ASSERT_TRUE(s.auto_install_updates == false);
    ASSERT_TRUE(s.show_update_badge == true);
    ASSERT_TRUE(s.update_frequency == UPDATE_FREQ_DAY);
    ASSERT_TRUE(s.link_brightness == false);
    ASSERT_TRUE(s.scale_clamped_brightness == false);
    ASSERT_TRUE(s.idle_dim_enabled == false);
    ASSERT_TRUE(s.idle_dim_timeout_sec == 300);
    ASSERT_TRUE(s.idle_dim_level == 10);
    ASSERT_TRUE(s.schedules_enabled == false);
    ASSERT_TRUE(s.schedule_count == 0);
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

    ASSERT_TRUE(hotkeys_parse_accelerator("Ctrl++", &mods, &vk));
    ASSERT_TRUE((mods & MOD_CONTROL) == MOD_CONTROL && vk == VK_OEM_PLUS);

    ASSERT_TRUE(hotkeys_parse_accelerator("Win+F24", &mods, &vk));
    ASSERT_TRUE((mods & MOD_WIN) == MOD_WIN && vk == VK_F24);

    ASSERT_TRUE(!hotkeys_parse_accelerator("Ctrl+Alt", &mods, &vk)); /* modifier only */
    ASSERT_TRUE(!hotkeys_parse_accelerator("A", &mods, &vk));        /* bare letter rejected */
    ASSERT_TRUE(!hotkeys_parse_accelerator("Space", &mods, &vk));    /* bare Space rejected */
    ASSERT_TRUE(!hotkeys_parse_accelerator("F1", &mods, &vk));       /* bare F1 rejected */
    ASSERT_TRUE(!hotkeys_parse_accelerator("Ctrl+F1abc", &mods, &vk));
    ASSERT_TRUE(!hotkeys_parse_accelerator("Ctrl+F25", &mods, &vk));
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
    write_s.right_click_action = CLICK_ACTION_TOGGLE_INVERSION;
    write_s.large_screen_threshold = 27.5;
    write_s.use_points_for_brightness = true;
    write_s.update_frequency = UPDATE_FREQ_WEEK;
    write_s.show_update_notification = false;
    write_s.auto_install_updates = true;
    write_s.show_update_badge = false;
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
    ASSERT_TRUE(read_s.right_click_action == CLICK_ACTION_TOGGLE_INVERSION);
    ASSERT_TRUE(fabs(read_s.large_screen_threshold - 27.5) < 0.1);
    ASSERT_TRUE(read_s.use_points_for_brightness == true);
    ASSERT_TRUE(read_s.update_frequency == UPDATE_FREQ_WEEK);
    ASSERT_TRUE(read_s.show_update_notification == false);
    ASSERT_TRUE(read_s.auto_install_updates == true);
    ASSERT_TRUE(read_s.show_update_badge == false);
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
    ASSERT_TRUE(s.smooth_transitions == false);
    ASSERT_TRUE(s.smooth_transition_ms == 400);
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

    /* Mid-slide T=0 does not falsely latch saw_settled before message processes */
    memset(&latch, 0, sizeof(latch));
    tbs[0].is_show = false;
    tbs[1].is_show = true;
    want_show[0] = false;
    want_show[1] = true;
    act = taskbar_decide_multi_action(tbs, want_show, hover, 2, hMon2);
    ASSERT_TRUE(!act.send_show && !act.send_hide);
    tbs[1].is_show = false;
    act = taskbar_decide_multi_action(tbs, want_show, hover, 2, hMon2);
    tbs[1].is_show = true; /* Explorer is momentarily still >=16px mid-slide down at T=0 */
    ASSERT_TRUE(taskbar_should_dispatch_action(&latch, tbs, want_show, hover, 2, &act, 1000ULL));
    ASSERT_TRUE(!latch.saw_settled);
    tbs[1].is_show = false; /* Finished sliding down at T=120ms */
    ASSERT_TRUE(!taskbar_should_dispatch_action(&latch, tbs, want_show, hover, 2, &act, 1120ULL));
    ASSERT_TRUE(taskbar_should_dispatch_action(&latch, tbs, want_show, hover, 2, &act, 1800ULL));

    /* Windows 11 AppBar coordination: both clear -> SHOW_ALL, any obscured -> AUTOHIDE */
    bool w11_clear[2] = { true, true };
    bool w11_mixed[2] = { false, true };
    bool w11_obsc[2]  = { false, false };
    bool w11_hover[2] = { false, false };
    ASSERT_TRUE(taskbar_decide_win11_appbar_action(w11_clear, w11_hover, 2, false, true, false) == WIN11_APPBAR_SHOW_ALL);
    ASSERT_TRUE(taskbar_decide_win11_appbar_action(w11_clear, w11_hover, 2, false, false, false) == WIN11_APPBAR_NONE);
    ASSERT_TRUE(taskbar_decide_win11_appbar_action(w11_mixed, w11_hover, 2, false, false, false) == WIN11_APPBAR_AUTOHIDE);
    ASSERT_TRUE(taskbar_decide_win11_appbar_action(w11_mixed, w11_hover, 2, false, true, false) == WIN11_APPBAR_NONE);
    ASSERT_TRUE(taskbar_decide_win11_appbar_action(w11_obsc, w11_hover, 2, false, false, false) == WIN11_APPBAR_AUTOHIDE);
    ASSERT_TRUE(taskbar_decide_win11_appbar_action(w11_obsc, w11_hover, 2, false, false, true) == WIN11_APPBAR_NONE);
    ASSERT_TRUE(taskbar_decide_win11_appbar_action(w11_clear, w11_hover, 2, true, false, false) == WIN11_APPBAR_AUTOHIDE);
    w11_hover[1] = true;
    ASSERT_TRUE(taskbar_decide_win11_appbar_action(w11_mixed, w11_hover, 2, false, false, false) == WIN11_APPBAR_NONE);
    ASSERT_TRUE(taskbar_decide_win11_appbar_action(w11_clear, w11_hover, 2, false, true, false) == WIN11_APPBAR_NONE);

    /* Zoomed window flush with taskbar top in ABS_ALWAYSONTOP counts as obscuring on its own monitor only */
    TaskbarInfo tb1 = { 0 };
    tb1.monitor = hMon1;
    tb1.rect.left = 0; tb1.rect.top = 1032; tb1.rect.right = 1920; tb1.rect.bottom = 1080;
    RECT flush_work = { 0, 0, 1920, 1032 };
    RECT touching_bar = { 100, 100, 800, 1035 };
    ASSERT_TRUE(!taskbar_rect_or_zoom_obscures_taskbar(&tb1, &flush_work, hMon1, false));
    ASSERT_TRUE(taskbar_rect_or_zoom_obscures_taskbar(&tb1, &flush_work, hMon1, true));
    ASSERT_TRUE(!taskbar_rect_or_zoom_obscures_taskbar(&tb1, &flush_work, hMon2, true));
    ASSERT_TRUE(taskbar_rect_or_zoom_obscures_taskbar(&tb1, &touching_bar, hMon1, false));

    /* Edge case: empty input */
    act = taskbar_decide_multi_action(NULL, want_show, hover, 0, NULL);
    ASSERT_TRUE(!act.send_show && !act.send_hide);
    ASSERT_TRUE(taskbar_decide_win11_appbar_action(NULL, w11_hover, 0, false, false, false) == WIN11_APPBAR_NONE);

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
    ASSERT_TRUE(updater_is_newer_version_ex("v2.4.0-beta.1", "2.3.5", true));
    ASSERT_TRUE(updater_is_newer_version_ex("v2.4.0-beta.2", "2.4.0-beta.1", true));
    ASSERT_TRUE(!updater_is_newer_version_ex("v2.4.0-beta.1", "2.4.0-beta.2", true));
    ASSERT_TRUE(updater_is_newer_version_ex("v2.4.0-beta.10", "2.4.0-beta.9", true));
    ASSERT_TRUE(!updater_is_newer_version_ex("v2.4.0-beta.9", "2.4.0-beta.10", true));
    ASSERT_TRUE(!updater_is_newer_version_ex("v2.4.0-beta.10", "2.4.0-beta.10", true));
    ASSERT_TRUE(!updater_is_newer_version_ex("v2.4.0-beta.02", "2.4.0-beta.2", true));
    ASSERT_TRUE(updater_is_newer_version_ex("v2.4.0-beta.9.1", "2.4.0-beta.9", true));
    ASSERT_TRUE(updater_is_newer_version_ex("v2.4.0-rc.1", "2.4.0-beta.10", true));
    ASSERT_TRUE(updater_is_newer_version_ex("v2.4.0-alpha.1", "2.4.0-alpha", true));
    ASSERT_TRUE(updater_is_newer_version_ex("v2.4.0-alpha", "2.4.0-1", true));
    ASSERT_TRUE(!updater_is_newer_version_ex("v2.4.0-1", "2.4.0-alpha", true));
    ASSERT_TRUE(updater_is_newer_version_ex("v2.4.0-beta.10+build.1", "2.4.0-beta.9+build.99", true));
    ASSERT_TRUE(!updater_is_newer_version_ex("v2.4.0-beta.10+build.2", "2.4.0-beta.10+build.1", true));
    ASSERT_TRUE(updater_is_newer_version("v2.3.5", "2.3.5-rc1"));
    ASSERT_TRUE(!updater_is_newer_version("", "2.3.5"));
    ASSERT_TRUE(!updater_is_newer_version("invalid", "2.3.5"));
    ASSERT_TRUE(!updater_is_newer_version("v2.3.5", ""));

    char hex[65];
    ASSERT_TRUE(updater_parse_sha256_digest(
        "sha256:0123456789ABCDEF0123456789abcdef0123456789ABCDEF0123456789abcdef", hex));
    ASSERT_TRUE(strcmp(hex, "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef") == 0);
    ASSERT_TRUE(!updater_parse_sha256_digest("sha1:0123456789abcdef0123456789abcdef01234567", hex));
    ASSERT_TRUE(!updater_parse_sha256_digest("sha256:1234", hex));
    ASSERT_TRUE(!updater_parse_sha256_digest(
        "sha256:zzzz456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef", hex));
    ASSERT_TRUE(!updater_parse_sha256_digest(NULL, hex));

    ASSERT_TRUE(updater_is_allowed_download_url(
        "https://github.com/anmolbyte/SmartTaskbarPlusPlus/releases/download/v2.3.8/SmartTaskbar_v2.3.8_Setup.exe"));
    ASSERT_TRUE(updater_is_allowed_download_url(
        "https://objects.githubusercontent.com/github-production-release-asset-123/file"));
    ASSERT_TRUE(!updater_is_allowed_download_url(
        "http://github.com/anmolbyte/SmartTaskbarPlusPlus/releases/latest"));
    ASSERT_TRUE(!updater_is_allowed_download_url(
        "https://github.com.evil.example/SmartTaskbar_Setup.exe"));
    ASSERT_TRUE(!updater_is_allowed_download_url(
        "https://evilgithub.com/SmartTaskbar_Setup.exe"));
    ASSERT_TRUE(!updater_is_allowed_download_url(
        "https://evilgithubusercontent.com/file"));

    const char *both_assets[] = { "SmartTaskbarDaemon.exe", "SmartTaskbar_v2.3.8_Setup.exe" };
    int idx = -1;
    bool is_inst = false;
    ASSERT_TRUE(updater_select_asset(both_assets, 2, true, &idx, &is_inst));
    ASSERT_TRUE(idx == 1 && is_inst == true);
    ASSERT_TRUE(updater_select_asset(both_assets, 2, false, &idx, &is_inst));
    ASSERT_TRUE(idx == 0 && is_inst == false);

    const char *exe_only[] = { "SmartTaskbarDaemon.exe" };
    ASSERT_TRUE(!updater_select_asset(exe_only, 1, true, &idx, &is_inst));
    ASSERT_TRUE(updater_select_asset(exe_only, 1, false, &idx, &is_inst));
    ASSERT_TRUE(idx == 0 && is_inst == false);

    const char *setup_only[] = { "SmartTaskbar_v2.3.8_Setup.exe" };
    ASSERT_TRUE(updater_select_asset(setup_only, 1, true, &idx, &is_inst));
    ASSERT_TRUE(idx == 0 && is_inst == true);
    ASSERT_TRUE(updater_select_asset(setup_only, 1, false, &idx, &is_inst));
    ASSERT_TRUE(idx == 0 && is_inst == true);

    /* Next-check deadline computation */
    AppSettings us;
    settings_get_default(&us);
    ULONGLONG wait_ms = 999999ULL;
    us.check_for_updates = false;
    ASSERT_TRUE(!updater_ms_until_next_check(&us, &wait_ms));
    ASSERT_TRUE(wait_ms == 0);

    us.check_for_updates = true;
    us.update_frequency = UPDATE_FREQ_DAY;
    settings_copy_str(us.last_update_check, sizeof(us.last_update_check), "0001-01-01T00:00:00");
    ASSERT_TRUE(updater_ms_until_next_check(&us, &wait_ms) && wait_ms == 0);
    ASSERT_TRUE(updater_should_check_now(&us));

    settings_format_now_utc_iso(us.last_update_check, sizeof(us.last_update_check));
    ASSERT_TRUE(updater_ms_until_next_check(&us, &wait_ms));
    ASSERT_TRUE(wait_ms > 23ULL * 3600ULL * 1000ULL && wait_ms <= 24ULL * 3600ULL * 1000ULL);
    ASSERT_TRUE(!updater_should_check_now(&us));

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
    ASSERT_TRUE(s.smooth_transitions == false);
    ASSERT_TRUE(s.smooth_transition_ms == 400);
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
    src.click_action = CLICK_ACTION_OPEN_MENU;
    src.right_click_action = CLICK_ACTION_SET_HIDE_MODE;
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
    ASSERT_TRUE(imported.click_action == CLICK_ACTION_OPEN_MENU);
    ASSERT_TRUE(imported.right_click_action == CLICK_ACTION_SET_HIDE_MODE);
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

int test_audit_regression_fixes(void) {
    printf("[TEST] Audit regression fixes (JSON strictness, UTF truncation, ISO TZ, Monitor ID, Clamps)...\n");

    /* 1. JSON strict number/escape/surrogate grammar & large double serialization */
    ASSERT_TRUE(json_parse("{\"a\": \"\\z\"}") == NULL);
    ASSERT_TRUE(json_parse("{\"a\": \"\\uD800\"}") == NULL);
    ASSERT_TRUE(json_parse("{\"a\": \"\\uDC00\"}") == NULL);
    ASSERT_TRUE(json_parse("{\"n\": 0x1p4}") == NULL);
    ASSERT_TRUE(json_parse("{\"n\": 01}") == NULL);

    JsonValue *surr = json_parse("{\"a\": \"\\uD83D\\uDE00\"}");
    ASSERT_TRUE(surr != NULL);
    ASSERT_STR_EQ(json_get_string_member(surr, "a", ""), "\xF0\x9F\x98\x80");
    json_free(surr);

    JsonValue *obj = json_new_object();
    ASSERT_TRUE(obj != NULL);
    ASSERT_TRUE(json_object_set(obj, "huge", json_new_number(1e30)));
    ASSERT_TRUE(json_object_set(obj, "neghuge", json_new_number(-1e30)));
    char *s_huge = json_serialize(obj, false);
    ASSERT_TRUE(s_huge != NULL);
    JsonValue *obj2 = json_parse(s_huge);
    ASSERT_TRUE(obj2 != NULL);
    JsonValue *vh = json_object_get(obj2, "huge");
    JsonValue *vn = json_object_get(obj2, "neghuge");
    ASSERT_TRUE(vh && vh->type == JSON_NUMBER && vh->u.num_val > 1e29);
    ASSERT_TRUE(vn && vn->type == JSON_NUMBER && vn->u.num_val < -1e29);
    free(s_huge);
    json_free(obj);
    json_free(obj2);

    /* 2. UTF-8 / UTF-16 codepoint-safe boundary truncation */
    const wchar_t cjk[4] = { 0x65E5, 0x672C, 0x8A9E, 0 }; /* 3 * 3 = 9 UTF-8 bytes */
    char utf8_trunc[8];
    wide_to_utf8(cjk, utf8_trunc, sizeof(utf8_trunc));
    ASSERT_TRUE(strlen(utf8_trunc) == 6); /* Fit 2 full chars (6 bytes), never slices 3rd */

    const char *emoji2 = "\xF0\x9F\x98\x80\xF0\x9F\x98\x80"; /* two surrogate-pair emojis */
    wchar_t w1[2];
    utf8_to_wide(emoji2, w1, 2);
    ASSERT_TRUE(w1[0] == L'\0'); /* Cannot fit 2-wchar surrogate pair into 1 char slot */
    wchar_t w3[3];
    utf8_to_wide(emoji2, w3, 3);
    ASSERT_TRUE(w3[0] == 0xD83D && w3[1] == 0xDE00 && w3[2] == L'\0');

    /* 3. ISO-8601 timezone offset without colon (-0500 == -05:00 == 17:00Z) */
    FILETIME ft_z, ft_col, ft_nocol;
    ASSERT_TRUE(settings_parse_iso_to_filetime_utc("2026-06-01T17:00:00Z", &ft_z));
    ASSERT_TRUE(settings_parse_iso_to_filetime_utc("2026-06-01T12:00:00-05:00", &ft_col));
    ASSERT_TRUE(settings_parse_iso_to_filetime_utc("2026-06-01T12:00:00-0500", &ft_nocol));
    ASSERT_TRUE(memcmp(&ft_z, &ft_col, sizeof(FILETIME)) == 0);
    ASSERT_TRUE(memcmp(&ft_z, &ft_nocol, sizeof(FILETIME)) == 0);

    /* 4. Temp-file import of extreme numeric enum & -0500 timestamp */
    wchar_t temp_dir[MAX_PATH], imp_path[MAX_PATH];
    GetTempPathW(MAX_PATH, temp_dir);
    swprintf(imp_path, MAX_PATH, L"%lsstpp_audit_imp_%lu.json", temp_dir, GetCurrentProcessId());
    FILE *f = _wfopen(imp_path, L"wb");
    ASSERT_TRUE(f != NULL);
    fputs("{\"AutoModeType\": 1e30, \"ClickAction\": -1e30, \"ActiveColorEffect\": \"Negative\", "
          "\"LastUpdateCheck\": \"2026-06-01T12:00:00-0500\"}", f);
    fclose(f);
    AppSettings imp_s;
    char imp_err[128];
    ASSERT_TRUE(settings_import_from_file(imp_path, &imp_s, imp_err, sizeof(imp_err)));
    ASSERT_TRUE(imp_s.auto_mode == AUTO_MODE_AUTO);
    ASSERT_TRUE(imp_s.click_action == CLICK_ACTION_TOGGLE_INVERSION);
    ASSERT_TRUE(imp_s.right_click_action == CLICK_ACTION_OPEN_MENU);
    FILETIME ft_imp;
    ASSERT_TRUE(settings_parse_iso_to_filetime_utc(imp_s.last_update_check, &ft_imp));
    ASSERT_TRUE(memcmp(&ft_z, &ft_imp, sizeof(FILETIME)) == 0);
    DeleteFileW(imp_path);

    /* 5. Monitor identity collision resistance */
    ASSERT_TRUE(!brightness_match_known_monitor("MON_DEL_1111", "PHY_DISPLAY2_0", false,
                                                "MON_SAM_2222", "PHY_DISPLAY2_0", false));
    ASSERT_TRUE(brightness_match_known_monitor("MON_DEL_1111", "PHY_DISPLAY2_0", false,
                                               "MON_DEL_1111", "PHY_DISPLAY3_0", false));
    ASSERT_TRUE(brightness_match_known_monitor("PHY_DISPLAY2_0", "PHY_DISPLAY2_0", false,
                                               "MON_DEL_1111", "PHY_DISPLAY2_0", false));
    ASSERT_TRUE(!brightness_match_known_monitor("WMI_ABC", "LEGACY_0", true,
                                                "WMI_ABC", "LEGACY_0", false));

    /* 6. Taskbar dispatch clamp for count > MAX_TASKBARS */
    TaskbarInfo tbs[MAX_TASKBARS + 2];
    bool want[MAX_TASKBARS + 2];
    bool hover[MAX_TASKBARS + 2];
    memset(tbs, 0, sizeof(tbs));
    for (int i = 0; i < MAX_TASKBARS + 2; i++) {
        tbs[i].monitor = (HMONITOR)(INT_PTR)(i + 1);
        tbs[i].is_show = false;
        want[i] = true;
        hover[i] = false;
    }
    tbs[0].is_primary = true;
    TaskbarMultiAction act = taskbar_decide_multi_action(tbs, want, hover, MAX_TASKBARS + 2, tbs[0].monitor);
    ASSERT_TRUE(act.send_show && act.show_monitor == tbs[0].monitor);
    TaskbarDispatchLatch latch;
    memset(&latch, 0, sizeof(latch));
    ASSERT_TRUE(taskbar_should_dispatch_action(&latch, tbs, want, hover, MAX_TASKBARS + 2, &act, 1000ULL));

    /* 7. Read-only diagonal query returns finite non-negative values and any >= primary */
    double diagPri = taskbar_engine_get_detected_diagonal_inches(SCREEN_DETECTION_PRIMARY);
    double diagAny = taskbar_engine_get_detected_diagonal_inches(SCREEN_DETECTION_ANY);
    ASSERT_TRUE(isfinite(diagPri) && diagPri >= 0.0);
    ASSERT_TRUE(isfinite(diagAny) && diagAny >= diagPri - 0.001);

    /* 8. Custom per-monitor diagonal override serialization & lookup */
    AppSettings mon_s;
    settings_get_default(&mon_s);
    mon_s.known_monitor_count = 3;
    settings_copy_str(mon_s.known_monitors[0].hardware_id, 128, "MON_DEL_1111");
    settings_copy_str(mon_s.known_monitors[0].legacy_id, 128, "PHY_DISPLAY2_0");
    mon_s.known_monitors[0].is_internal = false;
    mon_s.known_monitors[0].custom_diagonal_inches = 27.5;

    settings_copy_str(mon_s.known_monitors[1].hardware_id, 128, "WMI_DISPLAYAUO21ED");
    settings_copy_str(mon_s.known_monitors[1].device_name, 256, "DISPLAY\\AUO21ED\\4&12345&0&UID265988_0");
    mon_s.known_monitors[1].is_internal = true;
    mon_s.known_monitors[1].custom_diagonal_inches = 15.6;

    settings_copy_str(mon_s.known_monitors[2].hardware_id, 128, "PHY_DISPLAY9_0");
    settings_copy_str(mon_s.known_monitors[2].legacy_id, 128, "PHY_DISPLAY9_0");
    mon_s.known_monitors[2].custom_diagonal_inches = 32.0;

    ASSERT_TRUE(fabs(brightness_find_custom_diagonal_for_ids(&mon_s, "MON_DEL_1111", "PHY_DISPLAY3_0", "DEL1111") - 27.5) < 0.01);
    ASSERT_TRUE(brightness_find_custom_diagonal_for_ids(&mon_s, "MON_SAM_2222", "PHY_DISPLAY2_0", "SAM2222") == 0.0);
    ASSERT_TRUE(fabs(brightness_find_custom_diagonal_for_ids(&mon_s, "MON_AUO21ED", "PHY_DISPLAY1_0", "AUO21ED") - 15.6) < 0.01);
    ASSERT_TRUE(fabs(brightness_find_custom_diagonal_for_ids(&mon_s, "MON_NEW_9999", "PHY_DISPLAY9_0", "NEW9999") - 32.0) < 0.01);

    wchar_t mon_exp_path[MAX_PATH];
    swprintf(mon_exp_path, MAX_PATH, L"%lsstpp_audit_mondiag_%lu.json", temp_dir, GetCurrentProcessId());
    ASSERT_TRUE(settings_export_to_file(&mon_s, mon_exp_path));
    AppSettings mon_imp;
    ASSERT_TRUE(settings_import_from_file(mon_exp_path, &mon_imp, imp_err, sizeof(imp_err)));
    ASSERT_TRUE(mon_imp.known_monitor_count == 3);
    ASSERT_TRUE(fabs(mon_imp.known_monitors[0].custom_diagonal_inches - 27.5) < 0.01);
    ASSERT_TRUE(fabs(mon_imp.known_monitors[1].custom_diagonal_inches - 15.6) < 0.01);
    DeleteFileW(mon_exp_path);

    /* 9. MonitorNicknames WMI_ is_internal migration & out-of-range Feature/Action fallback */
    wchar_t feat_path[MAX_PATH];
    swprintf(feat_path, MAX_PATH, L"%lsstpp_audit_feat_%lu.json", temp_dir, GetCurrentProcessId());
    f = _wfopen(feat_path, L"wb");
    ASSERT_TRUE(f != NULL);
    fputs("{\"AutoModeType\":\"Auto\","
          "\"BrightnessShortcuts\":[{\"Id\":\"f1\",\"Accelerator\":\"Ctrl+Alt+Up\",\"Feature\":1e30,\"Action\":-1e30,\"Value\":10,\"Enabled\":true}],"
          "\"MonitorNicknames\":{\"WMI_PANEL1\":\"LaptopScreen\",\"MON_EXT1\":\"DeskScreen\"}}", f);
    fclose(f);
    AppSettings feat_imp;
    ASSERT_TRUE(settings_import_from_file(feat_path, &feat_imp, imp_err, sizeof(imp_err)));
    DeleteFileW(feat_path);
    ASSERT_TRUE(feat_imp.shortcut_count == 1);
    ASSERT_TRUE(feat_imp.shortcuts[0].feature == DDC_FEATURE_BRIGHTNESS);
    ASSERT_TRUE(feat_imp.shortcuts[0].action == SHORTCUT_INCREASE);
    bool found_wmi = false, found_ext = false;
    for (int i = 0; i < feat_imp.known_monitor_count; i++) {
        if (strcmp(feat_imp.known_monitors[i].hardware_id, "WMI_PANEL1") == 0) {
            found_wmi = true;
            ASSERT_TRUE(feat_imp.known_monitors[i].is_internal == true);
        } else if (strcmp(feat_imp.known_monitors[i].hardware_id, "MON_EXT1") == 0) {
            found_ext = true;
            ASSERT_TRUE(feat_imp.known_monitors[i].is_internal == false);
        }
    }
    ASSERT_TRUE(found_wmi && found_ext);

    /* 10. brightness_set_custom_diagonal < 1.0 normalization & clean shutdown */
    AppSettings bri_s;
    settings_get_default(&bri_s);
    brightness_init(NULL, &bri_s);
    settings_lock();
    int syn_idx = (bri_s.known_monitor_count < MAX_KNOWN_MONITORS) ? bri_s.known_monitor_count++ : (MAX_KNOWN_MONITORS - 1);
    memset(&bri_s.known_monitors[syn_idx], 0, sizeof(KnownMonitorEntry));
    settings_copy_str(bri_s.known_monitors[syn_idx].hardware_id, 128, "MON_TEST_CUST_01");
    settings_unlock();
    ASSERT_TRUE(brightness_set_custom_diagonal("MON_TEST_CUST_01", 24.0));
    ASSERT_TRUE(fabs(bri_s.known_monitors[syn_idx].custom_diagonal_inches - 24.0) < 0.01);
    ASSERT_TRUE(brightness_set_custom_diagonal("MON_TEST_CUST_01", 0.5));
    ASSERT_TRUE(bri_s.known_monitors[syn_idx].custom_diagonal_inches == 0.0);
    brightness_cleanup();

    /* 11. Long >=128-char float parsing in default and comma locales */
    char long_json[256];
    strcpy(long_json, "{\"num\":123.456789012345");
    size_t lj_len = strlen(long_json);
    while (lj_len < 190) long_json[lj_len++] = '1';
    long_json[lj_len++] = '}';
    long_json[lj_len] = '\0';

    JsonValue *lj = json_parse(long_json);
    ASSERT_TRUE(lj != NULL);
    JsonValue *lj_v = json_object_get(lj, "num");
    ASSERT_TRUE(lj_v && lj_v->type == JSON_NUMBER && fabs(lj_v->u.num_val - 123.456789012345) < 1e-9);
    json_free(lj);

    const char *cur_loc = setlocale(LC_NUMERIC, NULL);
    char saved_loc[128] = "C";
    if (cur_loc) settings_copy_str(saved_loc, sizeof(saved_loc), cur_loc);
    if (setlocale(LC_NUMERIC, "de-DE") != NULL || setlocale(LC_NUMERIC, "German") != NULL) {
        JsonValue *lj_loc = json_parse(long_json);
        setlocale(LC_NUMERIC, saved_loc);
        ASSERT_TRUE(lj_loc != NULL);
        JsonValue *lj_loc_v = json_object_get(lj_loc, "num");
        ASSERT_TRUE(lj_loc_v && lj_loc_v->type == JSON_NUMBER && fabs(lj_loc_v->u.num_val - 123.456789012345) < 1e-9);
        json_free(lj_loc);
    } else {
        setlocale(LC_NUMERIC, saved_loc);
    }

    /* 12. ddc_scale_from_raw huge-DWORD clamp & json_object_set same-pointer no-UAF */
    ASSERT_TRUE(ddc_scale_from_raw(0x80000000UL, 100) == 100);
    ASSERT_TRUE(ddc_scale_from_raw(0xFFFFFFFFUL, 1) == 100);
    JsonValue *same_obj = json_new_object();
    JsonValue *same_val = json_new_string("keep_alive");
    ASSERT_TRUE(same_obj && same_val);
    ASSERT_TRUE(json_object_set(same_obj, "k", same_val));
    ASSERT_TRUE(json_object_set(same_obj, "k", same_val));
    ASSERT_STR_EQ(json_get_string_member(same_obj, "k", ""), "keep_alive");
    json_free(same_obj);

    /* 13. Float-overflow rejection in CustomColorMatrices & yr > 9999 ISO rejection */
    FILETIME ft_yr;
    ASSERT_TRUE(!settings_parse_iso_to_filetime_utc("10000-01-01T00:00:00Z", &ft_yr));
    wchar_t mat_ovf_path[MAX_PATH];
    swprintf(mat_ovf_path, MAX_PATH, L"%lsstpp_audit_matovf_%lu.json", temp_dir, GetCurrentProcessId());
    f = _wfopen(mat_ovf_path, L"wb");
    ASSERT_TRUE(f != NULL);
    fputs("{\"AutoModeType\":\"Auto\",\"LargeScreenThreshold\":1e30,\"CustomColorMatrices\":[{\"Name\":\"InfMat\",\"Matrix\":[1e100,0,0,0,0,0,1,0,0,0,0,0,1,0,0,0,0,0,1,0,0,0,0,0,1]}]}", f);
    fclose(f);
    AppSettings ovf_s;
    ASSERT_TRUE(settings_import_from_file(mat_ovf_path, &ovf_s, imp_err, sizeof(imp_err)));
    ASSERT_TRUE(ovf_s.custom_matrix_count == 0);
    ASSERT_TRUE(fabs(ovf_s.large_screen_threshold - 42.0) < 0.01);
    DeleteFileW(mat_ovf_path);

    printf("  -> PASS\n");
    return 0;
}

int test_twinkle_monitorian_features(void) {
    printf("[TEST] Clamping, scaling, input source shortcuts, idle/schedule JSON & matching...\n");

    /* 1. Clamping & scaling math */
    ASSERT_TRUE(brightness_clamp_hw(5, 20, 80) == 20);
    ASSERT_TRUE(brightness_clamp_hw(95, 20, 80) == 80);
    ASSERT_TRUE(brightness_clamp_hw(50, 80, 20) == 50); /* swapped bounds handled */
    ASSERT_TRUE(brightness_clamp_hw(50, 40, 40) == 40);

    /* Direct clamp mode (scale_mode = false) */
    ASSERT_TRUE(brightness_hw_to_ui(50, 20, 80, false) == 50);
    ASSERT_TRUE(brightness_hw_to_ui(10, 20, 80, false) == 20);
    ASSERT_TRUE(brightness_ui_to_hw(10, 20, 80, false) == 20);
    ASSERT_TRUE(brightness_ui_to_hw(90, 20, 80, false) == 80);

    /* Scaled 0-100% mode (scale_mode = true) */
    ASSERT_TRUE(brightness_hw_to_ui(20, 20, 80, true) == 0);
    ASSERT_TRUE(brightness_hw_to_ui(50, 20, 80, true) == 50);
    ASSERT_TRUE(brightness_hw_to_ui(80, 20, 80, true) == 100);
    ASSERT_TRUE(brightness_ui_to_hw(0, 20, 80, true) == 20);
    ASSERT_TRUE(brightness_ui_to_hw(50, 20, 80, true) == 50);
    ASSERT_TRUE(brightness_ui_to_hw(100, 20, 80, true) == 80);
    ASSERT_TRUE(brightness_hw_to_ui(40, 40, 40, true) == 0);
    ASSERT_TRUE(brightness_ui_to_hw(50, 40, 40, true) == 40);

    /* 2. Full JSON save/load for new fields, InputSource shortcut, KnownMonitor clamps, Schedules */
    AppSettings s;
    settings_get_default(&s);
    ASSERT_TRUE(s.smooth_transitions == false);
    ASSERT_TRUE(s.smooth_transition_ms == 400);
    s.link_brightness = true;
    s.scale_clamped_brightness = true;
    s.idle_dim_enabled = true;
    s.idle_dim_timeout_sec = 180;
    s.idle_dim_level = 15;
    s.schedules_enabled = true;
    s.schedule_count = 3;

    settings_copy_str(s.schedules[0].id, 64, "sch-1");
    s.schedules[0].enabled = true;
    s.schedules[0].hour = 22;
    s.schedules[0].minute = 0;
    s.schedules[0].brightness = 25;
    settings_copy_str(s.schedules[0].target_monitor_id, 128, "ALL");
    s.schedules[0].effect_action = SCHED_EFFECT_SET;
    settings_copy_str(s.schedules[0].effect_name, 64, "NegativeRed");

    settings_copy_str(s.schedules[1].id, 64, "sch-2");
    s.schedules[1].enabled = true;
    s.schedules[1].hour = 22;
    s.schedules[1].minute = 0;
    s.schedules[1].brightness = 40;
    settings_copy_str(s.schedules[1].target_monitor_id, 128, "MON_EXT1");
    s.schedules[1].effect_action = SCHED_EFFECT_NONE;

    settings_copy_str(s.schedules[2].id, 64, "sch-3");
    s.schedules[2].enabled = false;
    s.schedules[2].hour = 0;
    s.schedules[2].minute = 0;
    s.schedules[2].brightness = 10;
    settings_copy_str(s.schedules[2].target_monitor_id, 128, "ALL");
    s.schedules[2].effect_action = SCHED_EFFECT_OFF;

    s.known_monitor_count = 1;
    settings_copy_str(s.known_monitors[0].hardware_id, 128, "MON_EXT1");
    settings_copy_str(s.known_monitors[0].system_model_name, 128, "Dell U2720Q");
    s.known_monitors[0].clamp_min = 15;
    s.known_monitors[0].clamp_max = 85;

    s.shortcut_count = 1;
    settings_copy_str(s.shortcuts[0].id, 64, "inp-1");
    settings_copy_str(s.shortcuts[0].accelerator, 128, "Ctrl+Alt+1");
    settings_copy_str(s.shortcuts[0].target_monitor_id, 128, "MON_EXT1");
    s.shortcuts[0].feature = DDC_FEATURE_INPUT_SOURCE;
    s.shortcuts[0].action = SHORTCUT_SET_TO;
    s.shortcuts[0].value = 0x11;
    s.shortcuts[0].enabled = true;

    ASSERT_TRUE(settings_save(&s));
    AppSettings loaded;
    ASSERT_TRUE(settings_load(&loaded));
    ASSERT_TRUE(loaded.link_brightness == true);
    ASSERT_TRUE(loaded.scale_clamped_brightness == true);
    ASSERT_TRUE(loaded.idle_dim_enabled == true);
    ASSERT_TRUE(loaded.idle_dim_timeout_sec == 180);
    ASSERT_TRUE(loaded.idle_dim_level == 15);
    ASSERT_TRUE(loaded.schedules_enabled == true);
    ASSERT_TRUE(loaded.schedule_count == 3);
    ASSERT_TRUE(loaded.schedules[0].hour == 22 && loaded.schedules[0].minute == 0 && loaded.schedules[0].brightness == 25);
    ASSERT_TRUE(loaded.schedules[0].effect_action == SCHED_EFFECT_SET);
    ASSERT_STR_EQ(loaded.schedules[0].effect_name, "NegativeRed");
    ASSERT_TRUE(loaded.schedules[2].enabled == false && loaded.schedules[2].effect_action == SCHED_EFFECT_OFF);
    ASSERT_TRUE(loaded.known_monitor_count == 1);
    ASSERT_TRUE(loaded.known_monitors[0].clamp_min == 15 && loaded.known_monitors[0].clamp_max == 85);
    ASSERT_TRUE(loaded.shortcut_count == 1);
    ASSERT_TRUE(loaded.shortcuts[0].feature == DDC_FEATURE_INPUT_SOURCE && loaded.shortcuts[0].value == 0x11);

    /* 3. Legacy KnownMonitors without MinBrightness/MaxBrightness defaults to 0..100 */
    wchar_t temp_dir[MAX_PATH], leg_path[MAX_PATH];
    GetTempPathW(MAX_PATH, temp_dir);
    swprintf(leg_path, MAX_PATH, L"%lsstpp_leg_mon_%lu.json", temp_dir, GetCurrentProcessId());
    FILE *f = _wfopen(leg_path, L"wb");
    ASSERT_TRUE(f != NULL);
    fputs("{\"KnownMonitors\":[{\"HardwareId\":\"MON_OLD\",\"SystemModelName\":\"OldMon\"}],"
          "\"BrightnessShortcuts\":[{\"Id\":\"i2\",\"Accelerator\":\"Ctrl+Alt+2\",\"Feature\":\"InputSource\",\"Value\":\"USBC\",\"Enabled\":true}]}", f);
    fclose(f);
    AppSettings leg_s;
    char err[128];
    ASSERT_TRUE(settings_import_from_file(leg_path, &leg_s, err, sizeof(err)));
    DeleteFileW(leg_path);
    ASSERT_TRUE(leg_s.known_monitor_count == 1);
    ASSERT_TRUE(leg_s.known_monitors[0].clamp_min == 0 && leg_s.known_monitors[0].clamp_max == 100);
    ASSERT_TRUE(leg_s.shortcut_count == 1 && leg_s.shortcuts[0].feature == DDC_FEATURE_INPUT_SOURCE && leg_s.shortcuts[0].value == 0x1B);

    /* 4. Schedule matching logic */
    int matches[MAX_SCHEDULE_RULES];
    /* Same-minute dual rules fire in order */
    int cnt = brightness_collect_matching_schedules(&loaded, 2026, 12, 17, 21 * 60 + 59,
                                                  2026, 12, 17, 22 * 60 + 0, matches, MAX_SCHEDULE_RULES);
    ASSERT_TRUE(cnt == 2 && matches[0] == 0 && matches[1] == 1);
    /* Same minute does not re-fire */
    cnt = brightness_collect_matching_schedules(&loaded, 2026, 12, 17, 22 * 60 + 0,
                                                2026, 12, 17, 22 * 60 + 0, matches, MAX_SCHEDULE_RULES);
    ASSERT_TRUE(cnt == 0);
    /* 2-minute hiccup catches up */
    cnt = brightness_collect_matching_schedules(&loaded, 2026, 12, 17, 21 * 60 + 59,
                                                2026, 12, 17, 22 * 60 + 1, matches, MAX_SCHEDULE_RULES);
    ASSERT_TRUE(cnt == 2);
    /* >2 minute sleep gap skips old 22:00 rules */
    cnt = brightness_collect_matching_schedules(&loaded, 2026, 12, 17, 21 * 60 + 0,
                                                2026, 12, 17, 22 * 60 + 5, matches, MAX_SCHEDULE_RULES);
    ASSERT_TRUE(cnt == 0);
    /* Midnight wrap + disabled rule ignored */
    loaded.schedules[2].enabled = true;
    cnt = brightness_collect_matching_schedules(&loaded, 2026, 12, 17, 23 * 60 + 59,
                                                2026, 12, 18, 0, matches, MAX_SCHEDULE_RULES);
    ASSERT_TRUE(cnt == 1 && matches[0] == 2);
    /* Disabled schedules master toggle returns 0 */
    loaded.schedules_enabled = false;
    cnt = brightness_collect_matching_schedules(&loaded, 2026, 12, 17, 23 * 60 + 59,
                                                2026, 12, 18, 0, matches, MAX_SCHEDULE_RULES);
    ASSERT_TRUE(cnt == 0);

    printf("  -> PASS\n");
    return 0;
}

static int test_part2_flux_solar_features(void) {
    printf("[TEST] Part 2 f.lux / CareUEyes & Solar Location features...\n");

    /* 1. Kelvin to RGB */
    float r = 0.0f, g = 0.0f, b = 0.0f;
    mag_kelvin_to_rgb(6500, &r, &g, &b);
    ASSERT_TRUE(fabs(r - 1.0f) < 0.01f && fabs(g - 1.0f) < 0.01f && fabs(b - 1.0f) < 0.01f);
    mag_kelvin_to_rgb(2700, &r, &g, &b);
    ASSERT_TRUE(r > g && g > b && b > 0.0f && r <= 1.0f);

    /* 2. Effective matrix composition + pause override */
    AppSettings s;
    settings_get_default(&s);
    ASSERT_TRUE(s.smooth_transitions == false);
    ASSERT_TRUE(s.smooth_transition_ms == 400);
    s.is_negative_enabled = false;
    s.color_temp_enabled = true;
    s.color_temp_kelvin = 3000;
    MAGCOLOREFFECT fx;
    mag_compute_effective_matrix(&s, true, -1, &fx);
    ASSERT_TRUE(mag_is_identity_matrix(&fx));

    mag_compute_effective_matrix(&s, false, -1, &fx);
    ASSERT_TRUE(!mag_is_identity_matrix(&fx));
    ASSERT_TRUE(fx.transform[0][0] > fx.transform[2][2]);

    /* Negative + Kelvin composition */
    s.is_negative_enabled = true;
    settings_copy_str(s.active_color_effect, sizeof(s.active_color_effect), "Negative");
    MAGCOLOREFFECT negFx;
    mag_compute_effective_matrix(&s, false, 3000, &negFx);
    ASSERT_TRUE(negFx.transform[0][0] < 0.0f);
    ASSERT_TRUE(fabs(negFx.transform[0][0]) > fabs(negFx.transform[2][2]));

    /* Override kelvin applies even if color_temp_enabled is false */
    s.is_negative_enabled = false;
    s.color_temp_enabled = false;
    MAGCOLOREFFECT ovFx;
    mag_compute_effective_matrix(&s, false, 2700, &ovFx);
    ASSERT_TRUE(!mag_is_identity_matrix(&ovFx));

    /* 3. Matrix lerp & equality */
    MAGCOLOREFFECT idFx, midFx;
    memset(&idFx, 0, sizeof(idFx));
    for (int i = 0; i < 5; i++) idFx.transform[i][i] = 1.0f;
    mag_lerp_matrix(&idFx, &fx, 0.5f, &midFx);
    ASSERT_TRUE(fabs(midFx.transform[2][2] - (0.5f + 0.5f * fx.transform[2][2])) < 0.001f);
    ASSERT_TRUE(mag_matrices_equal(&idFx, &idFx));
    ASSERT_TRUE(!mag_matrices_equal(&idFx, &fx));

    /* 4. NOAA solar sunrise/sunset + night factor */
    int sr = 0, ss = 0;
    /* San Francisco (37.77, -122.42) on 2026-06-21, PDT (UTC-7 = -420 min) */
    bool ok = solar_calc_sunrise_sunset(2026, 6, 21, 37.77, -122.42, -420, &sr, &ss);
    ASSERT_TRUE(ok);
    ASSERT_TRUE(sr > 300 && sr < 420);   /* ~05:48 */
    ASSERT_TRUE(ss > 1170 && ss < 1290); /* ~20:35 */

    /* Polar night should return false */
    ASSERT_TRUE(!solar_calc_sunrise_sunset(2026, 12, 21, 80.0, 0.0, 0, &sr, &ss));

    /* Night factor: day = 0, night = 1, midpoint of transition = 0.5 */
    ASSERT_TRUE(fabs(solar_compute_night_factor(720, 360, 1200, 60) - 0.0) < 0.001);
    ASSERT_TRUE(fabs(solar_compute_night_factor(100, 360, 1200, 60) - 1.0) < 0.001);
    ASSERT_TRUE(fabs(solar_compute_night_factor(1230, 360, 1200, 60) - 0.5) < 0.001);
    ASSERT_TRUE(fabs(solar_compute_night_factor(390, 360, 1200, 60) - 0.5) < 0.001);

    /* 5. Settings JSON roundtrip */
    s.color_temp_enabled = true;
    s.color_temp_kelvin = 3400;
    s.smooth_transitions = true;
    s.smooth_transition_ms = 750;
    s.pause_app_count = 2;
    settings_copy_str(s.pause_apps[0], sizeof(s.pause_apps[0]), "photoshop.exe");
    settings_copy_str(s.pause_apps[1], sizeof(s.pause_apps[1]), "vlc.exe");
    s.solar_enabled = true;
    s.solar_latitude = 37.7749;
    s.solar_longitude = -122.4194;
    s.solar_day_brightness = 85;
    s.solar_night_brightness = 25;
    s.solar_day_kelvin = 6200;
    s.solar_night_kelvin = 2700;
    s.solar_transition_min = 45;
    s.solar_control_brightness = true;
    s.solar_control_kelvin = false;
    s.solar_schedules_enabled = true;
    s.solar_schedule_count = 1;
    settings_copy_str(s.solar_schedules[0].id, sizeof(s.solar_schedules[0].id), "sol_1");
    s.solar_schedules[0].enabled = true;
    s.solar_schedules[0].hour = 21;
    s.solar_schedules[0].minute = 30;
    s.solar_schedules[0].kelvin = 2900;
    s.tray_icon_count = 2;
    s.tray_icons[0].metric = TRAY_METRIC_ICON;
    settings_copy_str(s.tray_icons[0].target_monitor_id, sizeof(s.tray_icons[0].target_monitor_id), "PRIMARY");
    s.tray_icons[0].text_color = RGB(255, 255, 255);
    settings_copy_str(s.tray_icons[0].font_name, sizeof(s.tray_icons[0].font_name), "Segoe UI");
    s.tray_icons[0].hide_when_display_hidden = true;
    s.tray_icons[0].click_action = TRAY_CLICK_USE_GLOBAL;
    s.tray_icons[0].right_click_action = (int)CLICK_ACTION_OPEN_MENU;
    settings_copy_str(s.click_effect, sizeof(s.click_effect), "Grayscale");
    settings_copy_str(s.right_click_effect, sizeof(s.right_click_effect), "");
    settings_copy_str(s.tray_icons[0].click_effect, sizeof(s.tray_icons[0].click_effect), "Sepia");
    settings_copy_str(s.tray_icons[0].right_click_effect, sizeof(s.tray_icons[0].right_click_effect), "");
    s.tray_icons[1].metric = TRAY_METRIC_BRIGHTNESS;
    settings_copy_str(s.tray_icons[1].target_monitor_id, sizeof(s.tray_icons[1].target_monitor_id), "ALL");
    s.tray_icons[1].text_color = RGB(255, 200, 0);
    settings_copy_str(s.tray_icons[1].font_name, sizeof(s.tray_icons[1].font_name), "Consolas");
    s.tray_icons[1].hide_when_display_hidden = false;
    s.tray_icons[1].click_action = (int)CLICK_ACTION_SET_SHOW_MODE;
    s.tray_icons[1].right_click_action = TRAY_CLICK_USE_GLOBAL;

    ASSERT_TRUE(settings_save(&s));
    AppSettings loaded;
    settings_get_default(&loaded);
    ASSERT_TRUE(settings_load(&loaded));
    ASSERT_TRUE(loaded.color_temp_enabled == true);
    ASSERT_TRUE(loaded.color_temp_kelvin == 3400);
    ASSERT_TRUE(loaded.smooth_transitions == true);
    ASSERT_TRUE(loaded.smooth_transition_ms == 750);
    ASSERT_TRUE(loaded.pause_app_count == 2);
    ASSERT_TRUE(strcmp(loaded.pause_apps[0], "photoshop.exe") == 0);
    ASSERT_TRUE(strcmp(loaded.pause_apps[1], "vlc.exe") == 0);
    ASSERT_TRUE(loaded.solar_enabled == true);
    ASSERT_TRUE(fabs(loaded.solar_latitude - 37.7749) < 0.001);
    ASSERT_TRUE(fabs(loaded.solar_longitude - (-122.4194)) < 0.001);
    ASSERT_TRUE(loaded.solar_day_brightness == 85);
    ASSERT_TRUE(loaded.solar_night_brightness == 25);
    ASSERT_TRUE(loaded.solar_day_kelvin == 6200);
    ASSERT_TRUE(loaded.solar_night_kelvin == 2700);
    ASSERT_TRUE(loaded.solar_transition_min == 45);
    ASSERT_TRUE(loaded.solar_control_brightness == true);
    ASSERT_TRUE(loaded.solar_control_kelvin == false);
    ASSERT_TRUE(loaded.solar_schedules_enabled == true);
    ASSERT_TRUE(loaded.solar_schedule_count == 1);
    ASSERT_TRUE(strcmp(loaded.solar_schedules[0].id, "sol_1") == 0);
    ASSERT_TRUE(loaded.solar_schedules[0].enabled == true);
    ASSERT_TRUE(loaded.solar_schedules[0].hour == 21);
    ASSERT_TRUE(loaded.solar_schedules[0].minute == 30);
    ASSERT_TRUE(loaded.solar_schedules[0].kelvin == 2900);
    ASSERT_TRUE(loaded.tray_icon_count == 2);
    ASSERT_TRUE(loaded.tray_icons[0].metric == TRAY_METRIC_ICON);
    ASSERT_TRUE(loaded.tray_icons[0].hide_when_display_hidden == true);
    ASSERT_TRUE(loaded.tray_icons[0].click_action == TRAY_CLICK_USE_GLOBAL);
    ASSERT_TRUE(loaded.tray_icons[0].right_click_action == (int)CLICK_ACTION_OPEN_MENU);
    ASSERT_TRUE(strcmp(loaded.click_effect, "Grayscale") == 0);
    ASSERT_TRUE(strcmp(loaded.right_click_effect, "") == 0);
    ASSERT_TRUE(strcmp(loaded.tray_icons[0].click_effect, "Sepia") == 0);
    ASSERT_TRUE(strcmp(loaded.tray_icons[0].right_click_effect, "") == 0);
    ASSERT_TRUE(loaded.tray_icons[1].metric == TRAY_METRIC_BRIGHTNESS);
    ASSERT_TRUE(strcmp(loaded.tray_icons[1].target_monitor_id, "ALL") == 0);
    ASSERT_TRUE(loaded.tray_icons[1].text_color == (DWORD)RGB(255, 200, 0));
    ASSERT_TRUE(strcmp(loaded.tray_icons[1].font_name, "Consolas") == 0);
    ASSERT_TRUE(loaded.tray_icons[1].hide_when_display_hidden == false);
    ASSERT_TRUE(loaded.tray_icons[1].click_action == (int)CLICK_ACTION_SET_SHOW_MODE);
    ASSERT_TRUE(loaded.tray_icons[1].right_click_action == TRAY_CLICK_USE_GLOBAL);

    printf("  -> PASS\n");
    return 0;
}

static int test_part3_taskbar_filter_and_per_mon(void) {
    printf("[TEST] Part 3 Per-monitor auto-hide & Taskbar window filter...\n");

    AppSettings s;
    settings_get_default(&s);
    ASSERT_TRUE(s.smooth_transitions == false);
    ASSERT_TRUE(s.smooth_transition_ms == 400);
    ASSERT_TRUE(s.per_monitor_autohide == false);
    ASSERT_TRUE(s.taskbar_filter_mode == 0);
    ASSERT_TRUE(s.taskbar_filter_count == 0);

    /* Disabled mode always passes */
    ASSERT_TRUE(taskbar_window_passes_filter(&s, "rainmeter.exe", L"RainmeterMeterWindow"));

    /* Blacklist mode ignores matching exe or class name (case-insensitive) */
    s.taskbar_filter_mode = 1;
    s.taskbar_filter_count = 2;
    settings_copy_str(s.taskbar_filter_apps[0], 64, "rainmeter.exe");
    settings_copy_str(s.taskbar_filter_apps[1], 64, "FloatingWidgetClass");
    ASSERT_TRUE(!taskbar_window_passes_filter(&s, "Rainmeter.EXE", L"AnyClass"));
    ASSERT_TRUE(!taskbar_window_passes_filter(&s, "other.exe", L"floatingwidgetclass"));
    ASSERT_TRUE(taskbar_window_passes_filter(&s, "chrome.exe", L"Chrome_WidgetWin_1"));

    /* Whitelist mode only passes matching exe or class name */
    s.taskbar_filter_mode = 2;
    ASSERT_TRUE(taskbar_window_passes_filter(&s, "rainmeter.exe", L"AnyClass"));
    ASSERT_TRUE(taskbar_window_passes_filter(&s, "other.exe", L"FloatingWidgetClass"));
    ASSERT_TRUE(!taskbar_window_passes_filter(&s, "chrome.exe", L"Chrome_WidgetWin_1"));

    /* Settings JSON roundtrip */
    s.per_monitor_autohide = true;
    ASSERT_TRUE(settings_save(&s));
    AppSettings loaded;
    settings_get_default(&loaded);
    ASSERT_TRUE(settings_load(&loaded));
    ASSERT_TRUE(loaded.per_monitor_autohide == true);
    ASSERT_TRUE(loaded.taskbar_filter_mode == 2);
    ASSERT_TRUE(loaded.taskbar_filter_count == 2);
    ASSERT_TRUE(strcmp(loaded.taskbar_filter_apps[0], "rainmeter.exe") == 0);
    ASSERT_TRUE(strcmp(loaded.taskbar_filter_apps[1], "FloatingWidgetClass") == 0);

    printf("  -> PASS\n");
    return 0;
}

static void set_edid_serial_descriptor(BYTE edid[128], int descriptor_index, const char *text) {
    int off = 54 + descriptor_index * 18;
    memset(&edid[off], 0, 18);
    edid[off + 3] = 0xFF;
    for (int k = 0; k < 13; k++) {
        edid[off + 5 + k] = (text[k] != '\0') ? (BYTE)text[k] : (BYTE)0x20;
    }
}

static int test_edid_serial_parsing(void) {
    printf("[TEST] EDID serial parsing (tag 0xFF descriptor, 32-bit fallback)...\n");
    BYTE edid[128];
    char serial[32];

    /* Descriptor serial in the third slot is sanitized and uppercased. */
    memset(edid, 0, sizeof(edid));
    set_edid_serial_descriptor(edid, 2, "ab-12 cd\nZZZ");
    ASSERT_TRUE(brightness_parse_edid_serial(edid, sizeof(edid), serial, sizeof(serial)));
    ASSERT_STR_EQ(serial, "AB12CD");

    /* The first usable 0xFF descriptor wins. */
    memset(edid, 0, sizeof(edid));
    set_edid_serial_descriptor(edid, 0, "FIRST1\n");
    set_edid_serial_descriptor(edid, 1, "SECOND2\n");
    ASSERT_TRUE(brightness_parse_edid_serial(edid, sizeof(edid), serial, sizeof(serial)));
    ASSERT_STR_EQ(serial, "FIRST1");

    /* Fourth descriptor slot is scanned too. */
    memset(edid, 0, sizeof(edid));
    set_edid_serial_descriptor(edid, 3, "M1N2B3\n");
    ASSERT_TRUE(brightness_parse_edid_serial(edid, sizeof(edid), serial, sizeof(serial)));
    ASSERT_STR_EQ(serial, "M1N2B3");

    /* Fallback to 32-bit little-endian serial at bytes 12..15. */
    memset(edid, 0, sizeof(edid));
    edid[12] = 0x78; edid[13] = 0x56; edid[14] = 0x34; edid[15] = 0x12;
    ASSERT_TRUE(brightness_parse_edid_serial(edid, sizeof(edid), serial, sizeof(serial)));
    ASSERT_STR_EQ(serial, "12345678");

    /* A one-character descriptor serial is too short; fall back to 32-bit serial. */
    memset(edid, 0, sizeof(edid));
    set_edid_serial_descriptor(edid, 0, "a\n");
    edid[12] = 42;
    ASSERT_TRUE(brightness_parse_edid_serial(edid, sizeof(edid), serial, sizeof(serial)));
    ASSERT_STR_EQ(serial, "0000002A");

    /* Bad descriptor and no usable 32-bit serial yields an empty serial. */
    memset(edid, 0, sizeof(edid));
    set_edid_serial_descriptor(edid, 1, "x\n");
    ASSERT_TRUE(!brightness_parse_edid_serial(edid, sizeof(edid), serial, sizeof(serial)));
    ASSERT_STR_EQ(serial, "");

    /* 0 and 0x01010101 are placeholder 32-bit serials and must be ignored. */
    memset(edid, 0, sizeof(edid));
    ASSERT_TRUE(!brightness_parse_edid_serial(edid, sizeof(edid), serial, sizeof(serial)));
    ASSERT_STR_EQ(serial, "");
    edid[12] = 0x01; edid[13] = 0x01; edid[14] = 0x01; edid[15] = 0x01;
    ASSERT_TRUE(!brightness_parse_edid_serial(edid, sizeof(edid), serial, sizeof(serial)));
    ASSERT_STR_EQ(serial, "");

    /* A valid descriptor serial wins even when the 32-bit serial is a placeholder. */
    memset(edid, 0, sizeof(edid));
    set_edid_serial_descriptor(edid, 3, "GOOD99\n");
    edid[12] = 0x01; edid[13] = 0x01; edid[14] = 0x01; edid[15] = 0x01;
    ASSERT_TRUE(brightness_parse_edid_serial(edid, sizeof(edid), serial, sizeof(serial)));
    ASSERT_STR_EQ(serial, "GOOD99");

    /* Short or missing EDID data is rejected and clears the output. */
    strcpy(serial, "OLD");
    ASSERT_TRUE(!brightness_parse_edid_serial(edid, 64, serial, sizeof(serial)));
    ASSERT_STR_EQ(serial, "");
    strcpy(serial, "OLD");
    ASSERT_TRUE(!brightness_parse_edid_serial(NULL, 128, serial, sizeof(serial)));
    ASSERT_STR_EQ(serial, "");

    /* Output buffer is bounded; serial is truncated, not overflowed. */
    memset(edid, 0, sizeof(edid));
    set_edid_serial_descriptor(edid, 0, "ABCDEFGH12345");
    char small[5];
    ASSERT_TRUE(brightness_parse_edid_serial(edid, sizeof(edid), small, sizeof(small)));
    ASSERT_STR_EQ(small, "ABCD");

    /* NULL output or zero buffer size is rejected safely. */
    ASSERT_TRUE(!brightness_parse_edid_serial(edid, sizeof(edid), NULL, 32));
    ASSERT_TRUE(!brightness_parse_edid_serial(edid, sizeof(edid), serial, 0));

    /* Exact-fit buffer keeps the full serial. */
    memset(edid, 0, sizeof(edid));
    set_edid_serial_descriptor(edid, 0, "ABCD\n");
    char exact[5];
    ASSERT_TRUE(brightness_parse_edid_serial(edid, sizeof(edid), exact, sizeof(exact)));
    ASSERT_STR_EQ(exact, "ABCD");

    printf("  -> PASS\n");
    return 0;
}

static int test_serial_pinned_monitor_matching(void) {
    printf("[TEST] Serial-pinned monitor IDs (reconnect across ports, distinct serials)...\n");

    const char *a_port1 = "MON_DISPLAYDELA105_SAAA11111";
    const char *b_port2 = "MON_DISPLAYDELA105_SBBB22222";
    const char *c_same_model = "MON_DISPLAYDELA105_SCCC33333";
    const char *other_model = "MON_DISPLAYSAMA0EC_SAAA11111";
    const char *old_path_id = "MON_MONITORDELA1054d36e96ee32511cebfc108002be103180001";

    /* Same serial id matches on any port and any volatile path suffix. */
    ASSERT_TRUE(brightness_match_known_monitor(a_port1, "PHY_DISPLAY1_0", false,
                                               a_port1, "PHY_DISPLAY3_0", false));
    /* Same model and same port, but a different serial: must not match. */
    ASSERT_TRUE(!brightness_match_known_monitor(a_port1, "PHY_DISPLAY1_0", false,
                                                c_same_model, "PHY_DISPLAY1_0", false));
    /* Different model, even with the same serial text: must not match. */
    ASSERT_TRUE(!brightness_match_known_monitor(a_port1, "PHY_DISPLAY1_0", false,
                                                other_model, "PHY_DISPLAY1_0", false));
    /* Old path-based saved id on the same port and model still migrates to a serial id. */
    ASSERT_TRUE(brightness_match_known_monitor(old_path_id, "PHY_DISPLAY1_0", false,
                                               c_same_model, "PHY_DISPLAY1_0", false));

    KnownMonitorEntry known[3];
    memset(known, 0, sizeof(known));
    settings_copy_str(known[0].hardware_id, sizeof(known[0].hardware_id), a_port1);
    settings_copy_str(known[0].legacy_id, sizeof(known[0].legacy_id), "PHY_DISPLAY1_0");
    settings_copy_str(known[1].hardware_id, sizeof(known[1].hardware_id), b_port2);
    settings_copy_str(known[1].legacy_id, sizeof(known[1].legacy_id), "PHY_DISPLAY2_0");
    settings_copy_str(known[2].hardware_id, sizeof(known[2].hardware_id), old_path_id);
    settings_copy_str(known[2].legacy_id, sizeof(known[2].legacy_id), "PHY_DISPLAY4_0");

    /* Two identical monitors: the serial picks the right entry even after a port swap. */
    bool used[3] = { false, false, false };
    ASSERT_TRUE(brightness_find_known_monitor_match(known, 2, used, b_port2, "PHY_DISPLAY1_0", false) == 1);
    used[1] = true;
    ASSERT_TRUE(brightness_find_known_monitor_match(known, 2, used, a_port1, "PHY_DISPLAY2_0", false) == 0);

    /* A third identical monitor with a new serial must not steal a saved entry. */
    used[0] = false; used[1] = false;
    ASSERT_TRUE(brightness_find_known_monitor_match(known, 2, used, c_same_model, "PHY_DISPLAY1_0", false) == -1);
    /* Even with only one unused entry left, a different serial blocks the model fallback. */
    used[1] = true;
    ASSERT_TRUE(brightness_find_known_monitor_match(known, 2, used, c_same_model, "PHY_DISPLAY3_0", false) == -1);

    /* A live serial id can still adopt an old path-based saved entry by unique model. */
    used[0] = true; used[1] = true; used[2] = false;
    ASSERT_TRUE(brightness_find_known_monitor_match(known, 3, used, c_same_model, "PHY_DISPLAY5_0", false) == 2);

    /* A live path-based id (no serial yet) can still match a saved serial entry on the same port. */
    used[0] = false; used[1] = true; used[2] = true;
    const char *live_path_id = "MON_MONITORDELA105ffffffffffffffffffffffffffffffff0001";
    ASSERT_TRUE(brightness_find_known_monitor_match(known, 3, used, live_path_id, "PHY_DISPLAY1_0", false) == 0);

    printf("  -> PASS\n");
    return 0;
}

static int test_serial_monitor_id_builder_and_resolve(void) {
    printf("[TEST] Serial monitor ID builder, model fallback guard, resolve selection...\n");
    char id_a[128], id_b[128], id_c[128], bad[128];

    /* Builder emits the exact MON_DISPLAY<EDID7>_S<SERIAL> id from parsed EDID values. */
    ASSERT_TRUE(brightness_format_serial_monitor_id("DELA105", "AAA11111", id_a, sizeof(id_a)));
    ASSERT_STR_EQ(id_a, "MON_DISPLAYDELA105_SAAA11111");
    ASSERT_TRUE(brightness_format_serial_monitor_id("DELA105", "BBB22222", id_b, sizeof(id_b)));
    ASSERT_TRUE(brightness_format_serial_monitor_id("DELA105", "CCC33333", id_c, sizeof(id_c)));

    /* Builder rejects malformed model codes, bad serials, and short buffers. */
    strcpy(bad, "OLD");
    ASSERT_TRUE(!brightness_format_serial_monitor_id("DELA10", "AAA11111", bad, sizeof(bad)));
    ASSERT_STR_EQ(bad, "");
    ASSERT_TRUE(!brightness_format_serial_monitor_id("DELA1056", "AAA11111", bad, sizeof(bad)));
    ASSERT_TRUE(!brightness_format_serial_monitor_id("DELA1!5", "AAA11111", bad, sizeof(bad)));
    ASSERT_TRUE(!brightness_format_serial_monitor_id("DELA105", "", bad, sizeof(bad)));
    ASSERT_TRUE(!brightness_format_serial_monitor_id("DELA105", "AA-11", bad, sizeof(bad)));
    char tiny[12];
    ASSERT_TRUE(!brightness_format_serial_monitor_id("DELA105", "AAA11111", tiny, sizeof(tiny)));
    ASSERT_STR_EQ(tiny, "");

    /* IDs emitted by the builder match across ports and conflict with other serials. */
    ASSERT_TRUE(brightness_match_known_monitor(id_a, "PHY_DISPLAY1_0", false,
                                               id_a, "PHY_DISPLAY2_0", false));
    ASSERT_TRUE(!brightness_match_known_monitor(id_a, "PHY_DISPLAY1_0", false,
                                                id_c, "PHY_DISPLAY1_0", false));
    /* Lowercase _s suffix is parsed the same way; a different serial still conflicts. */
    ASSERT_TRUE(!brightness_match_known_monitor("MON_DISPLAYDELA105_saaa11111", "PHY_DISPLAY1_0", false,
                                                id_c, "PHY_DISPLAY1_0", false));
    /* Short or malformed ids do not match a serial-pinned id. */
    ASSERT_TRUE(!brightness_match_known_monitor("MON_DISPLAY", "PHY_DISPLAY1_0", false,
                                                id_a, "PHY_DISPLAY1_0", false));
    /* Path-based MON_DISPLAY ids without a serial suffix still use port+model matching. */
    ASSERT_TRUE(brightness_match_known_monitor(
        "MON_DISPLAYDELA1054d36e96ee32511cebfc108002be103180001", "PHY_DISPLAY1_0", false,
        "MON_DISPLAYDELA105ffffffffffffffffffffffffffffffff0002", "PHY_DISPLAY1_0", false));

    /* Stale-id model fallback selects one live monitor, but not across serials. */
    MonitorInfo live[2];
    memset(live, 0, sizeof(live));
    settings_copy_str(live[0].hardware_id, sizeof(live[0].hardware_id), id_a);
    settings_copy_str(live[1].hardware_id, sizeof(live[1].hardware_id), id_b);
    MonitorInfo one_live[1];
    memset(one_live, 0, sizeof(one_live));
    settings_copy_str(one_live[0].hardware_id, sizeof(one_live[0].hardware_id), id_a);
    ASSERT_TRUE(brightness_find_live_monitor_by_model(one_live, 1,
                "MON_MONITORDELA1050000000000000000000000000000000001") == 0);
    ASSERT_TRUE(brightness_find_live_monitor_by_model(one_live, 1,
                "MON_DISPLAYDELA105_SCCC33333") == -1);
    ASSERT_TRUE(brightness_find_live_monitor_by_model(live, 2,
                "MON_MONITORDELA1050000000000000000000000000000000001") == -1);
    ASSERT_TRUE(brightness_find_live_monitor_by_model(live, 2, id_a) == 0);
    ASSERT_TRUE(brightness_find_live_monitor_by_model(live, 2, id_b) == 1);
    /* Internal panels are never picked by the external model fallback. */
    live[0].is_internal = true;
    ASSERT_TRUE(brightness_find_live_monitor_by_model(live, 1, id_a) == -1);

    printf("  -> PASS\n");
    return 0;
}

static int test_placeholder_and_ghost_pruning(void) {
    printf("[TEST] Placeholder monitor IDs and ghost entry pruning rules...\n");
    AppSettings s;
    settings_get_default(&s);
    KnownMonitorEntry km;
    memset(&km, 0, sizeof(km));
    settings_copy_str(km.hardware_id, sizeof(km.hardware_id), "PHY_DISPLAY1_0");
    settings_copy_str(km.legacy_id, sizeof(km.legacy_id), "PHY_DISPLAY1_0");
    km.clamp_max = 100;

    /* Offline uncustomized PHY_ entry with no saved references is pruned. */
    ASSERT_TRUE(brightness_should_prune_monitor(&km, false, &s));
    /* A matched (live) entry is kept. */
    ASSERT_TRUE(!brightness_should_prune_monitor(&km, true, &s));
    /* Placeholder Default_Monitor entries count as unstable and can be pruned. */
    settings_copy_str(km.hardware_id, sizeof(km.hardware_id),
                      "MON_DISPLAYDefault_Monitor5&1234&0&UID4352");
    ASSERT_TRUE(brightness_should_prune_monitor(&km, false, &s));
    /* Stable MON_ and WMI_ entries are never pruned. */
    settings_copy_str(km.hardware_id, sizeof(km.hardware_id), "MON_DISPLAYDELA105_SAAA11111");
    ASSERT_TRUE(!brightness_should_prune_monitor(&km, false, &s));
    settings_copy_str(km.hardware_id, sizeof(km.hardware_id), "WMI_DISPLAYDELA1051");
    ASSERT_TRUE(!brightness_should_prune_monitor(&km, false, &s));

    /* Customizations keep an unstable entry. */
    settings_copy_str(km.hardware_id, sizeof(km.hardware_id), "PHY_DISPLAY1_0");
    settings_copy_str(km.nickname, sizeof(km.nickname), "Desk");
    ASSERT_TRUE(!brightness_should_prune_monitor(&km, false, &s));
    km.nickname[0] = '\0';
    km.custom_diagonal_inches = 27.0;
    ASSERT_TRUE(!brightness_should_prune_monitor(&km, false, &s));
    km.custom_diagonal_inches = 0.0;
    km.clamp_min = 10;
    ASSERT_TRUE(!brightness_should_prune_monitor(&km, false, &s));
    km.clamp_min = 0;
    km.clamp_max = 80;
    ASSERT_TRUE(!brightness_should_prune_monitor(&km, false, &s));
    km.clamp_max = 100;

    /* A saved reference in a shortcut, schedule, or tray icon keeps the entry. */
    s.shortcut_count = 1;
    settings_copy_str(s.shortcuts[0].target_monitor_id, sizeof(s.shortcuts[0].target_monitor_id), "PHY_DISPLAY1_0");
    ASSERT_TRUE(!brightness_should_prune_monitor(&km, false, &s));
    s.shortcut_count = 0;
    s.schedule_count = 1;
    settings_copy_str(s.schedules[0].target_monitor_id, sizeof(s.schedules[0].target_monitor_id), "phy_display1_0");
    ASSERT_TRUE(!brightness_should_prune_monitor(&km, false, &s));
    s.schedule_count = 0;
    s.tray_icon_count = 1;
    settings_copy_str(s.tray_icons[0].target_monitor_id, sizeof(s.tray_icons[0].target_monitor_id), "PHY_DISPLAY1_0");
    ASSERT_TRUE(!brightness_should_prune_monitor(&km, false, &s));
    s.tray_icon_count = 0;
    ASSERT_TRUE(brightness_should_prune_monitor(&km, false, &s));

    /* Placeholder ids take the port fallback path in reconnect matching, not model matching. */
    ASSERT_TRUE(brightness_match_known_monitor(
        "MON_MONITORDELA1054d36e96ee32511cebfc108002be103180001", "PHY_DISPLAY1_0", false,
        "MON_DISPLAYDefault_Monitor5&1234&0&UID4352", "PHY_DISPLAY1_0", false));
    ASSERT_TRUE(!brightness_match_known_monitor(
        "MON_MONITORDELA1054d36e96ee32511cebfc108002be103180001", "PHY_DISPLAY1_0", false,
        "MON_DISPLAYDefault_Monitor5&1234&0&UID4352", "PHY_DISPLAY2_0", false));

    printf("  -> PASS\n");
    return 0;
}

static int test_monitor_reconnect_matching(void) {
    printf("[TEST] Monitor reconnect matching (volatile MON_ suffix, port priority, unique model fallback)...\n");

    const char *k_del_1 = "MON_MONITORDELA0EC4d36e96ee32511cebfc108002be103180001";
    const char *k_del_2 = "MON_MONITORDELA0EC4d36e96ee32511cebfc108002be103180002";
    const char *m_del_9 = "MON_MONITORDELA0EC4d36e96ee32511cebfc108002be103180009";
    const char *k_sam_1 = "MON_MONITORSAMA0EC4d36e96ee32511cebfc108002be103180001";

    /* Volatile suffix changed on the same port and same EDID model: must match. */
    ASSERT_TRUE(brightness_match_known_monitor(k_del_1, "PHY_DISPLAY1_0", false,
                                               m_del_9, "PHY_DISPLAY1_0", false));
    /* Same EDID model on a different port alone must not match in the strong matcher. */
    ASSERT_TRUE(!brightness_match_known_monitor(k_del_1, "PHY_DISPLAY1_0", false,
                                                m_del_9, "PHY_DISPLAY2_0", false));
    /* Different EDID model on the same port must not match. */
    ASSERT_TRUE(!brightness_match_known_monitor(k_del_1, "PHY_DISPLAY1_0", false,
                                                k_sam_1, "PHY_DISPLAY1_0", false));

    KnownMonitorEntry known[3];
    memset(known, 0, sizeof(known));
    settings_copy_str(known[0].hardware_id, sizeof(known[0].hardware_id), k_del_1);
    settings_copy_str(known[0].legacy_id, sizeof(known[0].legacy_id), "PHY_DISPLAY1_0");
    settings_copy_str(known[1].hardware_id, sizeof(known[1].hardware_id), k_del_2);
    settings_copy_str(known[1].legacy_id, sizeof(known[1].legacy_id), "PHY_DISPLAY2_0");

    /* Two identical monitors unused: port+model picks the right one even when suffix changed. */
    bool used[3] = { false, false, false };
    ASSERT_TRUE(brightness_find_known_monitor_match(known, 2, used, m_del_9, "PHY_DISPLAY2_0", false) == 1);
    /* Two identical monitors unused and live on an unknown port: ambiguous, no match. */
    ASSERT_TRUE(brightness_find_known_monitor_match(known, 2, used, m_del_9, "PHY_DISPLAY3_0", false) == -1);
    /* Same unknown port but only one unused candidate left: model fallback matches it. */
    used[0] = true;
    ASSERT_TRUE(brightness_find_known_monitor_match(known, 2, used, m_del_9, "PHY_DISPLAY3_0", false) == 1);
    /* Exact id wins even when another entry shares the model. */
    used[0] = false; used[1] = false;
    ASSERT_TRUE(brightness_find_known_monitor_match(known, 2, used, k_del_1, "PHY_DISPLAY3_0", false) == 0);
    /* Internal flag still separates WMI entries from external MON_ entries. */
    ASSERT_TRUE(brightness_find_known_monitor_match(known, 2, used, m_del_9, "PHY_DISPLAY1_0", true) == -1);

    printf("  -> PASS\n");
    return 0;
}

static int test_monitor_target_availability(void) {
    printf("[TEST] Tray icon target monitor availability...\n");

    /* PRIMARY, ALL, and empty targets are always available. */
    ASSERT_TRUE(brightness_monitor_target_available("PRIMARY"));
    ASSERT_TRUE(brightness_monitor_target_available("primary"));
    ASSERT_TRUE(brightness_monitor_target_available("ALL"));
    ASSERT_TRUE(brightness_monitor_target_available(""));
    ASSERT_TRUE(brightness_monitor_target_available(NULL));

    /* Specific monitor ids are unavailable while no live monitor matches them. */
    ASSERT_TRUE(!brightness_monitor_target_available("MON_DISPLAYFAKE00_SZZZZ99999"));
    ASSERT_TRUE(!brightness_monitor_target_available("PHY_DISPLAY99_0"));

    printf("  -> PASS\n");
    return 0;
}

int main(void) {
    printf("===========================================\n");
    printf("SmartTaskbar++ Unit Tests\n");
    printf("===========================================\n\n");

    wchar_t path[MAX_PATH], bak[MAX_PATH];
    settings_get_path(path, MAX_PATH);
    if (swprintf(bak, MAX_PATH, L"%ls.unittest.bak", path) < 0) return 1;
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
    res |= test_audit_regression_fixes();
    res |= test_twinkle_monitorian_features();
    res |= test_part2_flux_solar_features();
    res |= test_part3_taskbar_filter_and_per_mon();
    res |= test_monitor_reconnect_matching();
    res |= test_edid_serial_parsing();
    res |= test_serial_pinned_monitor_matching();
    res |= test_serial_monitor_id_builder_and_resolve();
    res |= test_placeholder_and_ghost_pruning();
    res |= test_monitor_target_availability();

    if (had_orig) {
        MoveFileExW(bak, path, MOVEFILE_REPLACE_EXISTING);
    } else {
        DeleteFileW(path);
    }

    if (res == 0) {
        printf("\n[ALL TESTS PASSED SUCCESSFULLY!]\n");
    } else {
        printf("\n[SOME TESTS FAILED!]\n");
    }
    return res;
}
