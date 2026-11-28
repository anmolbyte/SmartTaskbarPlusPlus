#pragma once

#include <windows.h>
#include <stdbool.h>
#include "settings.h"

void hotkeys_init(HWND hwnd, AppSettings *settings);
void hotkeys_cleanup(void);
void hotkeys_reload(void);
void hotkeys_suspend(bool pause);
void hotkeys_handle_message(WPARAM wParam, LPARAM lParam);

bool hotkeys_parse_accelerator(const char *accel, UINT *out_modifiers, UINT *out_vk);
bool hotkeys_vk_to_name(UINT vk, char *out_name, size_t max_len);
bool hotkeys_is_modifier_vk(UINT vk);
