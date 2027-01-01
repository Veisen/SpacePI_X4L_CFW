#include "proto_uart.h"
#include "dryer_config.h"
#include "lcd_panel.h"
#include "nv_store.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

__attribute__((weak)) void uart0_send_line(const char *s) { (void)s; }

void proto_uart_feed_line(const char *line, dryer_state_t *st, uint32_t now_ms,
                          dryer_preset_t presets[PRESET_MAX_COUNT],
                          uint8_t *preset_count) {
    char out[256];

    if (strncmp(line, "PING", 4) == 0) {
        safety_on_ping(st, now_ms);
        uart0_send_line("PONG\n");
        return;
    }

    if (strncmp(line, "STOP", 4) == 0) {
        unsigned int ch = 0;
        if (sscanf(line + 4, "%u", &ch) == 1 && ch < 2u) {
            safety_stop_zone(st, (uint8_t)ch, FAULT_NONE);
        } else {
            safety_stop_all(st, FAULT_NONE);
        }
        uart0_send_line("OK STOP\n");
        return;
    }

    if (strncmp(line, "SETZ ", 5) == 0) {
        unsigned int ch = 0, ttl = 120, fan = 1;
        float target = 0.0f;
        if (sscanf(line + 5, "%u %f %u %u", &ch, &target, &ttl, &fan) >= 2 &&
            ch < 2u && isfinite(target)) {
            safety_set_zone(st, (uint8_t)ch, target, ttl, fan != 0u, now_ms);
            uart0_send_line("OK SETZ\n");
        } else {
            uart0_send_line("ERR SETZ\n");
        }
        return;
    }

    if (strncmp(line, "RUNZ ", 5) == 0) {
        unsigned int ch = 0u, fan = 1u, rh_finish = 0u, source = 0u, continuous = 0u;
        unsigned long duration_s = 0u;
        float target = 0.0f, rh_target = RH_FINISH_DEFAULT_PCT;
        int parsed = sscanf(line + 5, "%u %f %lu %u %u %f %u %u",
                            &ch, &target, &duration_s, &fan, &rh_finish, &rh_target,
                            &source, &continuous);
        if ((parsed == 6 || parsed == 7 || parsed == 8) &&
            ch < 2u &&
            source <= (unsigned int)DRY_SOURCE_PRINT &&
            safety_start_cycle(st, (uint8_t)ch, target, (uint32_t)duration_s,
                               fan != 0u, rh_finish != 0u, rh_target)) {
            if (parsed >= 7) {
                safety_set_cycle_source(st, (uint8_t)ch, (dry_cycle_source_t)source);
            }
            if (parsed == 8) {
                safety_set_cycle_continuous(st, (uint8_t)ch, continuous != 0u);
            }
            uart0_send_line("OK RUNZ\n");
        } else {
            uart0_send_line("ERR RUNZ\n");
        }
        return;
    }

    if (strncmp(line, "PCNT ", 5) == 0) {
        unsigned int count = 0u;
        if (sscanf(line + 5, "%u", &count) == 1 && count <= UINT8_MAX &&
            dryer_presets_set_count(preset_count, (uint8_t)count)) {
            nv_store_mark_dirty(now_ms);
            uart0_send_line("OK PCNT\n");
        } else {
            uart0_send_line("ERR PCNT\n");
        }
        return;
    }

    if (strncmp(line, "PSET ", 5) == 0) {
        unsigned int index = 0u, rh_finish = 0u, keep_dry = 0u;
        unsigned long duration_s = 0u;
        char label[PRESET_LABEL_MAX + 1u] = { 0 };
        float target = 0.0f, rh_target = RH_FINISH_DEFAULT_PCT;
        int parsed = sscanf(line + 5, "%u %6s %f %lu %u %f %u",
                            &index, label, &target, &duration_s, &rh_finish,
                            &rh_target, &keep_dry);
        if ((parsed == 6 || parsed == 7) &&
            index < PRESET_MAX_COUNT &&
            dryer_preset_set(presets, (uint8_t)index, label, target,
                             (uint32_t)duration_s, rh_finish != 0u, rh_target,
                             keep_dry != 0u)) {
            nv_store_mark_dirty(now_ms);
            uart0_send_line("OK PSET\n");
        } else {
            uart0_send_line("ERR PSET\n");
        }
        return;
    }

    if (strncmp(line, "RHCFG ", 6) == 0) {
        unsigned long pause_s = 0u, resume_s = 0u;
        float hyst_pct = 0.0f;
        if (sscanf(line + 6, "%lu %f %lu", &pause_s, &hyst_pct, &resume_s) == 3 &&
            safety_set_rh_hold_cfg((uint32_t)pause_s, hyst_pct, (uint32_t)resume_s)) {
            nv_store_mark_dirty(now_ms);
            uart0_send_line("OK RHCFG\n");
        } else {
            uart0_send_line("ERR RHCFG\n");
        }
        return;
    }

    if (strncmp(line, "STAT", 4) == 0) {
        const zone_state_t *l = &st->z[0];
        const zone_state_t *r = &st->z[1];
        const dry_cycle_state_t *cl = &st->cycle[0];
        const dry_cycle_state_t *cr = &st->cycle[1];
        snprintf(out, sizeof(out),
                 "STAT L=%.1f,%.1f,%.1f,%lu,%u,%u,%u,%d R=%.1f,%.1f,%.1f,%lu,%u,%u,%u,%d LINK=%u "
                 "C0=%u,%lu,%lu,%u,%.1f,%u,%lu,%lu C1=%u,%lu,%lu,%u,%.1f,%u,%lu,%lu STB=%u SRC=%u,%u CNT=%u,%u\n",
                 l->temp_c, l->rh_pct, l->target_c, (unsigned long)l->ttl_remaining_s,
                 l->ptc_active ? 1u : 0u, l->fan_on ? 1u : 0u, (unsigned int)l->fault, (int)l->ntc_decic,
                 r->temp_c, r->rh_pct, r->target_c, (unsigned long)r->ttl_remaining_s,
                 r->ptc_active ? 1u : 0u, r->fan_on ? 1u : 0u, (unsigned int)r->fault, (int)r->ntc_decic,
                 st->link_ok ? 1u : 0u,
                 (unsigned int)cl->phase, (unsigned long)cl->duration_s,
                 (unsigned long)cl->remaining_s, cl->rh_finish_enabled ? 1u : 0u,
                 cl->rh_target_pct, l->rh_valid ? 1u : 0u,
                 (unsigned long)cl->rh_stable_s, (unsigned long)cl->rh_extension_remaining_s,
                 (unsigned int)cr->phase, (unsigned long)cr->duration_s,
                 (unsigned long)cr->remaining_s, cr->rh_finish_enabled ? 1u : 0u,
                 cr->rh_target_pct, r->rh_valid ? 1u : 0u,
                 (unsigned long)cr->rh_stable_s, (unsigned long)cr->rh_extension_remaining_s,
                 st->standby ? 1u : 0u,
                 (unsigned int)cl->source, (unsigned int)cr->source,
                 cl->continuous ? 1u : 0u, cr->continuous ? 1u : 0u);
        uart0_send_line(out);
        return;
    }

    if (strncmp(line, "VER", 3) == 0) {
        snprintf(out, sizeof(out), "VER %s\n", FW_VERSION_STR);
        uart0_send_line(out);
        return;
    }

    if (strncmp(line, "UNIT ", 5) == 0) {
        if (line[5] == 'F' || line[5] == 'f') {
            lcd_panel_set_fahrenheit(true);
            nv_store_mark_dirty(now_ms);
            uart0_send_line("OK UNIT F\n");
        } else {
            lcd_panel_set_fahrenheit(false);
            nv_store_mark_dirty(now_ms);
            uart0_send_line("OK UNIT C\n");
        }
        return;
    }

    if (strncmp(line, "LANG ", 5) == 0) {
        lcd_language_t language;
        if (strcmp(line + 5, "cs") == 0) language = LCD_LANG_CS;
        else if (strcmp(line + 5, "en") == 0) language = LCD_LANG_EN;
        else if (strcmp(line + 5, "de") == 0) language = LCD_LANG_DE;
        else if (strcmp(line + 5, "pl") == 0) language = LCD_LANG_PL;
        else if (strcmp(line + 5, "sk") == 0) language = LCD_LANG_SK;
        else if (strcmp(line + 5, "ru") == 0) language = LCD_LANG_RU;
        else if (strcmp(line + 5, "fr") == 0) language = LCD_LANG_FR;
        else if (strcmp(line + 5, "es") == 0) language = LCD_LANG_ES;
        else {
            uart0_send_line("ERR LANG\n");
            return;
        }
        lcd_panel_set_language(language);
        nv_store_mark_dirty(now_ms);
        uart0_send_line("OK LANG\n");
        return;
    }

    if (strncmp(line, "HITEMP ", 7) == 0) {
        bool en = (line[7] == '1');
        safety_set_high_temp(en);
        uart0_send_line(en ? "OK HITEMP 1\n" : "OK HITEMP 0\n");
        return;
    }

    if (strncmp(line, "STANDBY ", 8) == 0) {
        bool en = (line[8] == '1');
        safety_set_standby(st, en);
        uart0_send_line(en ? "OK STANDBY 1\n" : "OK STANDBY 0\n");
        return;
    }

    if (strncmp(line, "CALZ ", 5) == 0) {
        unsigned int ch = 0u;
        float temp_offset = 0.0f, rh_offset = 0.0f;
        if (sscanf(line + 5, "%u %f %f", &ch, &temp_offset, &rh_offset) == 3 &&
            safety_set_sensor_calibration(st, (uint8_t)ch, temp_offset, rh_offset)) {
            uart0_send_line("OK CALZ\n");
        } else {
            uart0_send_line("ERR CALZ\n");
        }
        return;
    }

    if (strcmp(line, "ENTER_BOOT") == 0) {
        safety_stop_all(st, FAULT_NONE);
        uart0_send_line("OK BOOT\n");
        for (volatile int d = 0; d < 200000; d++) {}
        *(volatile uint32_t *)BOOT_MAGIC_ADDR = BOOT_MAGIC_VALUE;
        NVIC_SystemReset();
        return;
    }

    uart0_send_line("ERR CMD\n");
}
