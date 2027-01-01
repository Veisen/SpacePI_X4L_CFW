#pragma once

#include "dryer_config.h"

typedef struct {
    char label[PRESET_LABEL_MAX + 1u];
    float target_c;
    uint32_t duration_s;
    bool rh_finish_enabled;
    float rh_target_pct;
    bool keep_dry;
} dryer_preset_t;

void dryer_presets_init(dryer_preset_t presets[PRESET_MAX_COUNT],
                        uint8_t *count);
bool dryer_preset_set(dryer_preset_t presets[PRESET_MAX_COUNT], uint8_t index,
                      const char *label, float target_c, uint32_t duration_s,
                      bool rh_finish_enabled, float rh_target_pct,
                      bool keep_dry);
bool dryer_presets_set_count(uint8_t *count, uint8_t new_count);
