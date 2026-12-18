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

void mag_kelvin_to_rgb(int kelvin, float *out_r, float *out_g, float *out_b);
void mag_apply_kelvin_to_matrix(MAGCOLOREFFECT *io_effect, int kelvin);
void mag_compute_effective_matrix(const AppSettings *settings, bool is_paused, int override_kelvin, MAGCOLOREFFECT *out_effect);
void mag_lerp_matrix(const MAGCOLOREFFECT *a, const MAGCOLOREFFECT *b, float t, MAGCOLOREFFECT *out_effect);
bool mag_matrices_equal(const MAGCOLOREFFECT *a, const MAGCOLOREFFECT *b);
bool mag_is_identity_matrix(const MAGCOLOREFFECT *effect);
void mag_get_current_matrix(MAGCOLOREFFECT *out_effect);
