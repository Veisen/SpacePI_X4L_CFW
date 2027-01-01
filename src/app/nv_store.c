#include "nv_store.h"
#include <stddef.h>
#include <string.h>
#include <math.h>

extern void hw_watchdog_feed(void);

#define NV_SAVE_DEBOUNCE_MS 2000u

static bool     s_dirty = false;
static uint32_t s_save_at_ms = 0u;

static uint32_t calc_crc32(const uint8_t *data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0u; i < len; i++) {
        crc ^= data[i];
        for (uint8_t b = 0u; b < 8u; b++) {
            crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
        }
    }
    return ~crc;
}

static uint32_t cfg_crc(const nv_config_t *cfg) {
    return calc_crc32((const uint8_t *)cfg, offsetof(nv_config_t, crc32));
}

bool nv_store_load(nv_config_t *out) {
    if (out == NULL) return false;
    const nv_config_t *flash_cfg = (const nv_config_t *)CFG_FLASH_ADDR;
    if (flash_cfg->magic != NV_STORE_MAGIC || flash_cfg->version != NV_STORE_VERSION) {
        return false;
    }
    nv_config_t tmp;
    memcpy(&tmp, flash_cfg, sizeof(tmp));
    if (tmp.crc32 != cfg_crc(&tmp)) {
        return false;
    }
    if (tmp.language > 7u || tmp.unit_f > 1u ||
        tmp.preset_count == 0u || tmp.preset_count > PRESET_MAX_COUNT) {
        return false;
    }
    if (tmp.rh_pause_s < 30u || tmp.rh_pause_s > 3600u ||
        !isfinite(tmp.rh_hyst_pct) || tmp.rh_hyst_pct < 1.0f || tmp.rh_hyst_pct > 20.0f ||
        tmp.rh_resume_s < 10u || tmp.rh_resume_s > 600u) {
        tmp.rh_pause_s = RH_FINISH_STABLE_S;
        tmp.rh_hyst_pct = RH_HOLD_HYSTERESIS_PCT;
        tmp.rh_resume_s = RH_HOLD_RESUME_STABLE_S;
    }
    for (uint8_t i = 0u; i < PRESET_MAX_COUNT; i++) {
        tmp.presets[i].label[PRESET_LABEL_MAX] = '\0';
        if (!isfinite(tmp.presets[i].target_c) ||
            tmp.presets[i].target_c < 35.0f || tmp.presets[i].target_c > 90.0f ||
            tmp.presets[i].duration_s < 1800u || tmp.presets[i].duration_s > 86400u ||
            !isfinite(tmp.presets[i].rh_target_pct)) {
            return false;
        }
    }
    *out = tmp;
    return true;
}

bool nv_store_save(const nv_config_t *cfg) {
    if (cfg == NULL) return false;
    nv_config_t rec = *cfg;
    rec.magic = NV_STORE_MAGIC;
    rec.version = NV_STORE_VERSION;
    rec.reserved[0] = 0u;
    rec.reserved[1] = 0u;
    rec.reserved[2] = 0u;
    rec.crc32 = cfg_crc(&rec);

    /* Skip erase/write when Flash already holds identical contents (zero wear). */
    if (memcmp((const void *)CFG_FLASH_ADDR, &rec, sizeof(rec)) == 0) {
        return true;
    }

    hw_watchdog_feed();
    fmc_unlock();
    fmc_flag_clear(FMC_FLAG_BANK0_END | FMC_FLAG_BANK0_WPERR | FMC_FLAG_BANK0_PGERR);
    if (fmc_page_erase(CFG_FLASH_ADDR) != FMC_READY) {
        fmc_lock();
        hw_watchdog_feed();
        return false;
    }

    const uint8_t *src = (const uint8_t *)&rec;
    size_t total = sizeof(rec);
    for (size_t off = 0u; off < total; off += 4u) {
        uint32_t word = 0xFFFFFFFFu;
        size_t chunk = (total - off >= 4u) ? 4u : (total - off);
        memcpy(&word, src + off, chunk);
        if (fmc_word_program(CFG_FLASH_ADDR + (uint32_t)off, word) != FMC_READY) {
            fmc_lock();
            hw_watchdog_feed();
            return false;
        }
    }
    fmc_lock();
    hw_watchdog_feed();
    return memcmp((const void *)CFG_FLASH_ADDR, &rec, sizeof(rec)) == 0;
}

void nv_store_mark_dirty(uint32_t now_ms) {
    s_dirty = true;
    s_save_at_ms = now_ms + NV_SAVE_DEBOUNCE_MS;
}

bool nv_store_should_flush(uint32_t now_ms) {
    return s_dirty && (int32_t)(now_ms - s_save_at_ms) >= 0;
}

void nv_store_clear_dirty(void) {
    s_dirty = false;
}
