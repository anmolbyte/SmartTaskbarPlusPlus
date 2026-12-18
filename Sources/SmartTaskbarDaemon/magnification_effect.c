#include "magnification_effect.h"
#include <string.h>
#include <math.h>

typedef BOOL (WINAPI *pfnMagInitialize)(void);
typedef BOOL (WINAPI *pfnMagUninitialize)(void);
typedef BOOL (WINAPI *pfnMagSetFullscreenColorEffect)(MAGCOLOREFFECT *pEffect);

static HMODULE g_hMagDll = NULL;
static pfnMagInitialize g_pfnMagInit = NULL;
static pfnMagUninitialize g_pfnMagUninit = NULL;
static pfnMagSetFullscreenColorEffect g_pfnMagSetColorEffect = NULL;
static bool g_isInitialized = false;
static MAGCOLOREFFECT g_currentMatrix;
static bool g_hasCurrentMatrix = false;

static void matrix_multiply(const float a[5][5], const float b[5][5], float out[5][5]) {
    for (int i = 0; i < 5; i++) {
        for (int j = 0; j < 5; j++) {
            float sum = 0.0f;
            for (int k = 0; k < 5; k++) {
                sum += a[i][k] * b[k][j];
            }
            out[i][j] = sum;
        }
    }
}

static const float MAT_IDENTITY[5][5] = {
    { 1.0f, 0.0f, 0.0f, 0.0f, 0.0f },
    { 0.0f, 1.0f, 0.0f, 0.0f, 0.0f },
    { 0.0f, 0.0f, 1.0f, 0.0f, 0.0f },
    { 0.0f, 0.0f, 0.0f, 1.0f, 0.0f },
    { 0.0f, 0.0f, 0.0f, 0.0f, 1.0f }
};

static const float MAT_NEGATIVE[5][5] = {
    { -1.0f,  0.0f,  0.0f, 0.0f, 0.0f },
    {  0.0f, -1.0f,  0.0f, 0.0f, 0.0f },
    {  0.0f,  0.0f, -1.0f, 0.0f, 0.0f },
    {  0.0f,  0.0f,  0.0f, 1.0f, 0.0f },
    {  1.0f,  1.0f,  1.0f, 0.0f, 1.0f }
};

static const float MAT_GRAYSCALE[5][5] = {
    { 0.3f, 0.3f, 0.3f, 0.0f, 0.0f },
    { 0.6f, 0.6f, 0.6f, 0.0f, 0.0f },
    { 0.1f, 0.1f, 0.1f, 0.0f, 0.0f },
    { 0.0f, 0.0f, 0.0f, 1.0f, 0.0f },
    { 0.0f, 0.0f, 0.0f, 0.0f, 1.0f }
};

static const float MAT_SEPIA[5][5] = {
    { 0.393f, 0.349f, 0.272f, 0.0f, 0.0f },
    { 0.769f, 0.686f, 0.534f, 0.0f, 0.0f },
    { 0.189f, 0.168f, 0.131f, 0.0f, 0.0f },
    { 0.0f,   0.0f,   0.0f,   1.0f, 0.0f },
    { 0.0f,   0.0f,   0.0f,   0.0f, 1.0f }
};

static const float MAT_RED_BASE[5][5] = {
    { 1.0f, 0.0f, 0.0f, 0.0f, 0.0f },
    { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
    { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
    { 0.0f, 0.0f, 0.0f, 1.0f, 0.0f },
    { 0.0f, 0.0f, 0.0f, 0.0f, 1.0f }
};

static const float MAT_HUESHIFT180[5][5] = {
    { -0.3333333f,  0.6666667f,  0.6666667f, 0.0f, 0.0f },
    {  0.6666667f, -0.3333333f,  0.6666667f, 0.0f, 0.0f },
    {  0.6666667f,  0.6666667f, -0.3333333f, 0.0f, 0.0f },
    {  0.0f,        0.0f,        0.0f,        1.0f, 0.0f },
    {  0.0f,        0.0f,        0.0f,        0.0f, 1.0f }
};

static const float MAT_SMART_1[5][5] = {
    {  1.0f, -1.0f, -1.0f, 0.0f, 0.0f },
    { -1.0f,  1.0f, -1.0f, 0.0f, 0.0f },
    { -1.0f, -1.0f,  1.0f, 0.0f, 0.0f },
    {  0.0f,  0.0f,  0.0f, 1.0f, 0.0f },
    {  1.0f,  1.0f,  1.0f, 0.0f, 1.0f }
};

static const float MAT_SMART_2[5][5] = {
    {  0.39f, -0.62f, -0.62f, 0.0f, 0.0f },
    { -1.21f, -0.22f, -1.22f, 0.0f, 0.0f },
    { -0.16f, -0.16f,  0.84f, 0.0f, 0.0f },
    {   0.0f,   0.0f,   0.0f, 1.0f, 0.0f },
    {   1.0f,   1.0f,   1.0f, 0.0f, 1.0f }
};

static const float MAT_SMART_3[5][5] = {
    {     1.089508f,   -0.9326327f, -0.932633042f, 0.0f, 0.0f },
    {  -1.81771779f,    0.1683074f,  -1.84169245f, 0.0f, 0.0f },
    { -0.244589478f, -0.247815639f,    1.7621845f, 0.0f, 0.0f },
    {          0.0f,          0.0f,          0.0f, 1.0f, 0.0f },
    {          1.0f,          1.0f,          1.0f, 0.0f, 1.0f }
};

static const float MAT_SMART_4[5][5] = {
    {  0.50f, -0.78f, -0.78f, 0.0f, 0.0f },
    { -0.56f,  0.72f, -0.56f, 0.0f, 0.0f },
    { -0.94f, -0.94f,  0.34f, 0.0f, 0.0f },
    {   0.0f,   0.0f,   0.0f, 1.0f, 0.0f },
    {   1.0f,   1.0f,   1.0f, 0.0f, 1.0f }
};

bool mag_init(void) {
    if (g_isInitialized) return true;

    if (!g_hMagDll) {
        g_hMagDll = LoadLibraryW(L"magnification.dll");
        if (!g_hMagDll) return false;
    }

    FARPROC pInit = GetProcAddress(g_hMagDll, "MagInitialize");
    FARPROC pUninit = GetProcAddress(g_hMagDll, "MagUninitialize");
    FARPROC pSetEffect = GetProcAddress(g_hMagDll, "MagSetFullscreenColorEffect");

    memcpy(&g_pfnMagInit, &pInit, sizeof(pInit));
    memcpy(&g_pfnMagUninit, &pUninit, sizeof(pUninit));
    memcpy(&g_pfnMagSetColorEffect, &pSetEffect, sizeof(pSetEffect));

    if (g_pfnMagInit && g_pfnMagSetColorEffect) {
        g_isInitialized = g_pfnMagInit();
        return g_isInitialized;
    }
    return false;
}

void mag_uninit(void) {
    if (g_isInitialized) {
        mag_restore_default();
        if (g_pfnMagUninit) {
            g_pfnMagUninit();
        }
        g_isInitialized = false;
    }
    if (g_hMagDll) {
        FreeLibrary(g_hMagDll);
        g_hMagDll = NULL;
    }
    g_pfnMagInit = NULL;
    g_pfnMagUninit = NULL;
    g_pfnMagSetColorEffect = NULL;
}

static const char * const g_builtinThemeNames[] = {
    "Negative",
    "GrayScale",
    "Sepia",
    "Red",
    "HueShift180",
    "NegativeGrayScale",
    "NegativeSepia",
    "NegativeRed",
    "NegativeHueShift180",
    "NegativeHueShift180Variation1",
    "NegativeHueShift180Variation2",
    "NegativeHueShift180Variation3",
    "NegativeHueShift180Variation4"
};

int mag_get_builtin_count(void) {
    return (int)(sizeof(g_builtinThemeNames) / sizeof(g_builtinThemeNames[0]));
}

const char *mag_get_builtin_name(int index) {
    if (index < 0 || index >= mag_get_builtin_count()) return NULL;
    return g_builtinThemeNames[index];
}

bool mag_is_builtin_effect(const char *name) {
    if (!name || !*name) return false;
    if (_stricmp(name, "Identity") == 0) return true;
    int n = mag_get_builtin_count();
    for (int i = 0; i < n; i++) {
        if (_stricmp(name, g_builtinThemeNames[i]) == 0) return true;
    }
    return false;
}

static bool get_builtin_matrix(const char *name, MAGCOLOREFFECT *out_effect) {
    if (!out_effect) return false;
    if (!name || _stricmp(name, "Identity") == 0) {
        memcpy(out_effect->transform, MAT_IDENTITY, sizeof(MAT_IDENTITY));
        return true;
    } else if (_stricmp(name, "Negative") == 0) {
        memcpy(out_effect->transform, MAT_NEGATIVE, sizeof(MAT_NEGATIVE));
        return true;
    } else if (_stricmp(name, "GrayScale") == 0) {
        memcpy(out_effect->transform, MAT_GRAYSCALE, sizeof(MAT_GRAYSCALE));
        return true;
    } else if (_stricmp(name, "Sepia") == 0) {
        memcpy(out_effect->transform, MAT_SEPIA, sizeof(MAT_SEPIA));
        return true;
    } else if (_stricmp(name, "Red") == 0) {
        matrix_multiply(MAT_GRAYSCALE, MAT_RED_BASE, out_effect->transform);
        return true;
    } else if (_stricmp(name, "HueShift180") == 0) {
        memcpy(out_effect->transform, MAT_HUESHIFT180, sizeof(MAT_HUESHIFT180));
        return true;
    } else if (_stricmp(name, "NegativeGrayScale") == 0) {
        matrix_multiply(MAT_NEGATIVE, MAT_GRAYSCALE, out_effect->transform);
        return true;
    } else if (_stricmp(name, "NegativeSepia") == 0) {
        matrix_multiply(MAT_NEGATIVE, MAT_SEPIA, out_effect->transform);
        return true;
    } else if (_stricmp(name, "NegativeRed") == 0) {
        float neg_gray[5][5];
        matrix_multiply(MAT_NEGATIVE, MAT_GRAYSCALE, neg_gray);
        matrix_multiply(neg_gray, MAT_RED_BASE, out_effect->transform);
        return true;
    } else if (_stricmp(name, "NegativeHueShift180") == 0) {
        matrix_multiply(MAT_NEGATIVE, MAT_HUESHIFT180, out_effect->transform);
        return true;
    } else if (_stricmp(name, "NegativeHueShift180Variation1") == 0) {
        memcpy(out_effect->transform, MAT_SMART_1, sizeof(MAT_SMART_1));
        return true;
    } else if (_stricmp(name, "NegativeHueShift180Variation2") == 0) {
        memcpy(out_effect->transform, MAT_SMART_2, sizeof(MAT_SMART_2));
        return true;
    } else if (_stricmp(name, "NegativeHueShift180Variation3") == 0) {
        memcpy(out_effect->transform, MAT_SMART_3, sizeof(MAT_SMART_3));
        return true;
    } else if (_stricmp(name, "NegativeHueShift180Variation4") == 0) {
        memcpy(out_effect->transform, MAT_SMART_4, sizeof(MAT_SMART_4));
        return true;
    }
    return false;
}

void mag_get_matrix_by_name(const char *name, MAGCOLOREFFECT *out_effect) {
    if (!out_effect) return;
    if (!get_builtin_matrix(name, out_effect)) {
        memcpy(out_effect->transform, MAT_IDENTITY, sizeof(MAT_IDENTITY));
    }
}

void mag_get_matrix_for_settings(const char *name, const AppSettings *settings, MAGCOLOREFFECT *out_effect) {
    if (!out_effect) return;
    if (get_builtin_matrix(name, out_effect)) return;

    if (name && *name && settings) {
        for (int i = 0; i < settings->custom_matrix_count && i < MAX_CUSTOM_MATRICES; i++) {
            if (_stricmp(settings->custom_matrices[i].name, name) == 0) {
                memcpy(out_effect->transform, settings->custom_matrices[i].matrix, sizeof(out_effect->transform));
                return;
            }
        }
    }
    memcpy(out_effect->transform, MAT_IDENTITY, sizeof(MAT_IDENTITY));
}

bool mag_apply_matrix(const MAGCOLOREFFECT *effect) {
    if (!effect) return false;
    if (!mag_init()) return false;
    MAGCOLOREFFECT copy = *effect;
    bool ok = (g_pfnMagSetColorEffect(&copy) != FALSE);
    if (ok) {
        g_currentMatrix = copy;
        g_hasCurrentMatrix = true;
    }
    return ok;
}

bool mag_apply_effect_with_settings(const char *effect_name, const AppSettings *settings) {
    MAGCOLOREFFECT effect;
    mag_get_matrix_for_settings(effect_name, settings, &effect);
    return mag_apply_matrix(&effect);
}

bool mag_apply_effect(const char *effect_name) {
    return mag_apply_effect_with_settings(effect_name, NULL);
}

bool mag_restore_default(void) {
    memcpy(g_currentMatrix.transform, MAT_IDENTITY, sizeof(MAT_IDENTITY));
    g_hasCurrentMatrix = true;
    if (!g_isInitialized) return true;
    if (g_pfnMagSetColorEffect) {
        MAGCOLOREFFECT effect;
        memcpy(effect.transform, MAT_IDENTITY, sizeof(MAT_IDENTITY));
        return g_pfnMagSetColorEffect(&effect) != FALSE;
    }
    return false;
}

void mag_get_current_matrix(MAGCOLOREFFECT *out_effect) {
    if (!out_effect) return;
    if (g_hasCurrentMatrix) {
        *out_effect = g_currentMatrix;
    } else {
        memcpy(out_effect->transform, MAT_IDENTITY, sizeof(MAT_IDENTITY));
    }
}

void mag_kelvin_to_rgb(int kelvin, float *out_r, float *out_g, float *out_b) {
    if (kelvin < 1000) kelvin = 1000;
    if (kelvin > 6500) kelvin = 6500;
    if (kelvin >= 6500) {
        if (out_r) *out_r = 1.0f;
        if (out_g) *out_g = 1.0f;
        if (out_b) *out_b = 1.0f;
        return;
    }

    double temp = (double)kelvin / 100.0;
    double r = 255.0;
    double g = 0.0;
    double b = 0.0;

    if (temp <= 66.0) {
        r = 255.0;
        g = 99.4708025861 * log(temp) - 161.1195681661;
        if (temp <= 19.0) {
            b = 0.0;
        } else {
            b = 138.5177312231 * log(temp - 10.0) - 305.0447927307;
        }
    } else {
        r = 329.698727446 * pow(temp - 60.0, -0.1332047592);
        g = 288.1221695283 * pow(temp - 60.0, -0.0755148492);
        b = 255.0;
    }

    if (r < 0.0) r = 0.0;
    if (r > 255.0) r = 255.0;
    if (g < 0.0) g = 0.0;
    if (g > 255.0) g = 255.0;
    if (b < 0.0) b = 0.0;
    if (b > 255.0) b = 255.0;

    if (out_r) *out_r = (float)(r / 255.0);
    if (out_g) *out_g = (float)(g / 255.0);
    if (out_b) *out_b = (float)(b / 255.0);
}

void mag_apply_kelvin_to_matrix(MAGCOLOREFFECT *io_effect, int kelvin) {
    if (!io_effect || kelvin >= 6500) return;
    float rm = 1.0f, gm = 1.0f, bm = 1.0f;
    mag_kelvin_to_rgb(kelvin, &rm, &gm, &bm);
    for (int r = 0; r < 5; r++) {
        io_effect->transform[r][0] *= rm;
        io_effect->transform[r][1] *= gm;
        io_effect->transform[r][2] *= bm;
    }
}

void mag_compute_effective_matrix(const AppSettings *settings, bool is_paused, int override_kelvin, MAGCOLOREFFECT *out_effect) {
    if (!out_effect) return;
    if (!settings || is_paused) {
        memcpy(out_effect->transform, MAT_IDENTITY, sizeof(MAT_IDENTITY));
        return;
    }

    if (settings->is_negative_enabled) {
        mag_get_matrix_for_settings(settings->active_color_effect, settings, out_effect);
    } else {
        memcpy(out_effect->transform, MAT_IDENTITY, sizeof(MAT_IDENTITY));
    }

    int eff_kelvin = 6500;
    if (override_kelvin > 0) {
        eff_kelvin = override_kelvin;
    } else if (settings->color_temp_enabled) {
        eff_kelvin = settings->color_temp_kelvin;
    }

    if (eff_kelvin < 6500) {
        mag_apply_kelvin_to_matrix(out_effect, eff_kelvin);
    }
}

void mag_lerp_matrix(const MAGCOLOREFFECT *a, const MAGCOLOREFFECT *b, float t, MAGCOLOREFFECT *out_effect) {
    if (!a || !b || !out_effect) return;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    float inv = 1.0f - t;
    for (int r = 0; r < 5; r++) {
        for (int c = 0; c < 5; c++) {
            out_effect->transform[r][c] = a->transform[r][c] * inv + b->transform[r][c] * t;
        }
    }
}

bool mag_matrices_equal(const MAGCOLOREFFECT *a, const MAGCOLOREFFECT *b) {
    if (!a || !b) return false;
    for (int r = 0; r < 5; r++) {
        for (int c = 0; c < 5; c++) {
            if (fabsf(a->transform[r][c] - b->transform[r][c]) > 0.0005f) return false;
        }
    }
    return true;
}

bool mag_is_identity_matrix(const MAGCOLOREFFECT *effect) {
    if (!effect) return true;
    for (int r = 0; r < 5; r++) {
        for (int c = 0; c < 5; c++) {
            float want = (r == c) ? 1.0f : 0.0f;
            if (fabsf(effect->transform[r][c] - want) > 0.0005f) return false;
        }
    }
    return true;
}
