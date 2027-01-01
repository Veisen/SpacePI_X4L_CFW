#include "presets.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

static const dryer_preset_t DEFAULT_PRESETS[PRESET_DEFAULT_COUNT] = {
    { "PLA",  50.0f, 14400u, false, RH_FINISH_DEFAULT_PCT, false },
    { "TPU",  60.0f, 21600u, false, RH_FINISH_DEFAULT_PCT, false },
    { "PETG", 65.0f, 21600u, false, RH_FINISH_DEFAULT_PCT, false },
    { "PC",   70.0f, 28800u, false, RH_FINISH_DEFAULT_PCT, false }
};

static bool preset_label_valid(const char *label) {
    if (label == NULL) return false;
    size_t len = strlen(label);
    if (len == 0u || len > PRESET_LABEL_MAX) return false;
    for (size_t i = 0u; i < len; i++) {
        char c = label[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) {
            return false;
        }
    }
    return true;
}

void dryer_presets_init(dryer_preset_t presets[PRESET_MAX_COUNT],
                        uint8_t *count) {
    for (uint8_t i = 0u; i < PRESET_MAX_COUNT; i++) {
        memset(&presets[i], 0, sizeof(presets[i]));
        snprintf(presets[i].label, sizeof(presets[i].label), "P%u",
                 (unsigned int)(i + 1u));
        presets[i].target_c = 50.0f;
        presets[i].duration_s = 14400u;
        presets[i].rh_target_pct = RH_FINISH_DEFAULT_PCT;
    }
    memcpy(presets, DEFAULT_PRESETS, sizeof(DEFAULT_PRESETS));
    *count = PRESET_DEFAULT_COUNT;
}

bool dryer_preset_set(dryer_preset_t presets[PRESET_MAX_COUNT], uint8_t index,
                      const char *label, float target_c, uint32_t duration_s,
                      bool rh_finish_enabled, float rh_target_pct,
                      bool keep_dry) {
    if (index >= PRESET_MAX_COUNT || !preset_label_valid(label) ||
        !isfinite(target_c) || target_c < 35.0f || target_c > 90.0f ||
        duration_s < 1800u || duration_s > 86400u ||
        !isfinite(rh_target_pct) ||
        (rh_finish_enabled &&
         (rh_target_pct < RH_FINISH_MIN_PCT || rh_target_pct > RH_FINISH_MAX_PCT))) {
        return false;
    }

    dryer_preset_t *preset = &presets[index];
    memset(preset->label, 0, sizeof(preset->label));
    memcpy(preset->label, label, strlen(label));
    preset->target_c = target_c;
    preset->duration_s = duration_s;
    preset->rh_finish_enabled = rh_finish_enabled;
    preset->rh_target_pct = rh_target_pct;
    preset->keep_dry = keep_dry;
    return true;
}

bool dryer_presets_set_count(uint8_t *count, uint8_t new_count) {
    if (new_count == 0u || new_count > PRESET_MAX_COUNT) return false;
    *count = new_count;
    return true;
}
