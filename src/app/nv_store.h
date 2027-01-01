#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "dryer_config.h"
#include "presets.h"

#define NV_STORE_MAGIC   0x58344C31u /* "X4L1" */
#define NV_STORE_VERSION 1u

typedef struct {
    uint32_t magic;
    uint16_t version;
    uint8_t  language;
    uint8_t  unit_f;
    uint8_t  preset_count;
    uint8_t  reserved[3];
    uint32_t rh_pause_s;
    float    rh_hyst_pct;
    uint32_t rh_resume_s;
    dryer_preset_t presets[PRESET_MAX_COUNT];
    uint32_t crc32;
} nv_config_t;

bool nv_store_load(nv_config_t *out);
bool nv_store_save(const nv_config_t *cfg);
void nv_store_mark_dirty(uint32_t now_ms);
bool nv_store_should_flush(uint32_t now_ms);
void nv_store_clear_dirty(void);
