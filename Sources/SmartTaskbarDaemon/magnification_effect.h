#pragma once

#include <windows.h>
#include <stdbool.h>
#include "settings.h"

typedef struct {
    float transform[5][5];
} MAGCOLOREFFECT;

bool mag_init(void);
void mag_uninit(void);
bool mag_apply_effect(const char *effect_name);
bool mag_apply_effect_with_settings(const char *effect_name, const AppSettings *settings);
bool mag_apply_matrix(const MAGCOLOREFFECT *effect);
bool mag_restore_default(void);
void mag_get_matrix_by_name(const char *name, MAGCOLOREFFECT *out_effect);
void mag_get_matrix_for_settings(const char *name, const AppSettings *settings, MAGCOLOREFFECT *out_effect);
bool mag_is_builtin_effect(const char *name);
int mag_get_builtin_count(void);
const char *mag_get_builtin_name(int index);
