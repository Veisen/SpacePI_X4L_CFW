#include <stdio.h>
#include <string.h>
#include "dryer_config.h"
#include "safety.h"
#include "sensors.h"
#include "lcd_panel.h"
#include "proto_uart.h"
#include "nv_store.h"

static const char *const LANG_CODES[8] = {
    "cs", "en", "de", "pl", "sk", "ru", "fr", "es"
};

static void flush_nv_store(const dryer_preset_t presets[PRESET_MAX_COUNT],
                           uint8_t preset_count) {
    nv_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.language = (uint8_t)lcd_panel_get_language();
    cfg.unit_f = lcd_panel_is_fahrenheit() ? 1u : 0u;
    cfg.preset_count = preset_count;
    safety_get_rh_hold_cfg(&cfg.rh_pause_s, &cfg.rh_hyst_pct, &cfg.rh_resume_s);
    memcpy(cfg.presets, presets, sizeof(cfg.presets));
    if (nv_store_save(&cfg)) {
        nv_store_clear_dirty();
    }
}

extern void hw_init(void);
extern uint32_t millis_now(void);
extern int uart0_read_line(char *buf, int max_len);
extern uint8_t hw_buttons_poll(uint32_t now_ms);
extern void uart0_send_line(const char *s);
extern bool hw_watchdog_init(void);
extern void hw_watchdog_feed(void);
extern void hw_set_lcd_power(bool on);

static void send_btn_apply(uint8_t ch, float temp_c, uint32_t dur_s,
                           bool rh_finish_enabled, float rh_target_pct,
                           dry_cycle_source_t source, bool continuous) {
    char cmd[80];
    snprintf(cmd, sizeof(cmd), "BTN APPLY %u %.1f %lu %u %.1f %u %u\n",
             (unsigned int)ch, temp_c, (unsigned long)dur_s,
             rh_finish_enabled ? 1u : 0u, rh_target_pct,
             (unsigned int)source, continuous ? 1u : 0u);
    uart0_send_line(cmd);
}

static void send_btn_stop(uint8_t ch) {
    char cmd[24];
    snprintf(cmd, sizeof(cmd), "BTN STOP %u\n", (unsigned int)ch);
    uart0_send_line(cmd);
}

int main(void) {
    dryer_state_t state;
    dryer_preset_t presets[PRESET_MAX_COUNT];
    uint8_t preset_count = PRESET_DEFAULT_COUNT;
    char line[256];

    uint8_t         loc_idx[2]   = { 0u, 0u };
    float           loc_set[2]   = { 50.0f, 50.0f };
    uint32_t        loc_dur[2]   = { 14400u, 14400u };
    bool            loc_rh_finish[2] = { false, false };
    float           loc_rh_target[2] = { RH_FINISH_DEFAULT_PCT, RH_FINISH_DEFAULT_PCT };
    bool            loc_continuous[2] = { false, false };
    dry_cycle_source_t loc_source[2] = { DRY_SOURCE_PRESET, DRY_SOURCE_PRESET };
    lcd_edit_mode_t edit_mode[2] = { LCD_EDIT_NONE, LCD_EDIT_NONE };
    uint32_t        edit_ms[2]   = { 0u, 0u };

#ifdef USE_BOOTLOADER
    SCB->VTOR = APP_BASE_ADDR;
#endif

    hw_init();
    uint32_t now = millis_now();
    safety_init(&state, now);
    dryer_presets_init(presets, &preset_count);
    {
        nv_config_t saved;
        if (nv_store_load(&saved)) {
            lcd_panel_set_language((lcd_language_t)saved.language);
            lcd_panel_set_fahrenheit(saved.unit_f != 0u);
            (void)safety_set_rh_hold_cfg(saved.rh_pause_s, saved.rh_hyst_pct, saved.rh_resume_s);
            preset_count = saved.preset_count;
            memcpy(presets, saved.presets, sizeof(saved.presets));
            for (uint8_t i = 0u; i < 2u; i++) {
                loc_set[i] = presets[0].target_c;
                loc_dur[i] = presets[0].duration_s;
                loc_rh_finish[i] = presets[0].rh_finish_enabled;
                loc_rh_target[i] = presets[0].rh_target_pct;
                loc_continuous[i] = presets[0].keep_dry;
            }
        }
    }
    lcd_panel_init_start(now);

    uint32_t last_1s = now;
    uint8_t active_zone = 0u;
    bool prev_standby = false;
    uint8_t standby_sensor_div = 0u;
    if (!hw_watchdog_init()) {
        safety_stop_all(&state, FAULT_WATCHDOG);
        uint32_t last_sensor_poll = now;
        for (;;) {
            now = millis_now();
            if ((now - last_sensor_poll) >= 1000u) {
                last_sensor_poll += 1000u;
                sensors_poll(&state);
            }
            safety_evaluate(&state, now);
            lcd_panel_tick(&state, now);
        }
    }

    for (;;) {
        hw_watchdog_feed();
        now = millis_now();

        if (uart0_read_line(line, sizeof(line)) > 0) {
            proto_uart_feed_line(line, &state, now, presets, &preset_count);
        }

        for (uint8_t i = 0u; i < 2u; i++) {
            if (loc_idx[i] >= preset_count) loc_idx[i] = 0u;
        }

        uint8_t btn = hw_buttons_poll(now);
        if (btn != 0u && state.standby) {
            safety_set_standby(&state, false);
            if (state.link_ok) {
                uart0_send_line("BTN WAKE\n");
            }
            btn = 0u; /* spotřebuj stisk na probuzení */
        }
        if (btn != 0u) {
            if (btn & 1u) { /* Krátký PA2: přepnutí L / R */
                if (edit_mode[active_zone] != LCD_EDIT_NONE) {
                    edit_mode[active_zone] = LCD_EDIT_NONE;
                    lcd_panel_set_edit(active_zone, LCD_EDIT_NONE,
                                       loc_set[active_zone], loc_dur[active_zone],
                                       loc_rh_finish[active_zone], loc_rh_target[active_zone],
                                       loc_continuous[active_zone],
                                       presets[loc_idx[active_zone]].label);
                }
                active_zone ^= 1u;
                lcd_panel_select_zone(active_zone, now);
            }

            zone_state_t *z = &state.z[active_zone];
            bool running = (z->target_c > 1.0f &&
                            (z->ttl_remaining_s > 0u ||
                             state.cycle[active_zone].phase != DRY_CYCLE_IDLE));

            /* Před vstupem do editace běžící komory převezmi aktuální cíl z UI */
            if ((btn & (2u | 4u | 8u)) && edit_mode[active_zone] == LCD_EDIT_NONE && running) {
                loc_set[active_zone] = z->target_c;
                if (state.cycle[active_zone].phase != DRY_CYCLE_IDLE) {
                    loc_dur[active_zone] = state.cycle[active_zone].duration_s;
                    loc_rh_finish[active_zone] = state.cycle[active_zone].rh_finish_enabled;
                    loc_rh_target[active_zone] = state.cycle[active_zone].rh_target_pct;
                    loc_continuous[active_zone] = state.cycle[active_zone].continuous;
                    loc_source[active_zone] = state.cycle[active_zone].source;
                } else if (!state.link_ok) {
                    loc_dur[active_zone] = z->ttl_remaining_s;
                }
            }

            if (btn & 32u) { /* Dlouhý PA2 (L/R >= 1.5 s): systémové menu UNIT / LANG */
                edit_mode[active_zone] = (edit_mode[active_zone] == LCD_EDIT_UNIT ||
                                          edit_mode[active_zone] == LCD_EDIT_LANG)
                                         ? LCD_EDIT_NONE : LCD_EDIT_UNIT;
                edit_ms[active_zone] = now;
            }

            if (btn & 8u) { /* SET: cykluje editovací položky */
                if (edit_mode[active_zone] == LCD_EDIT_UNIT) {
                    edit_mode[active_zone] = LCD_EDIT_LANG;
                } else if (edit_mode[active_zone] == LCD_EDIT_LANG) {
                    edit_mode[active_zone] = LCD_EDIT_NONE;
                } else {
                    edit_mode[active_zone] = (lcd_edit_mode_t)((edit_mode[active_zone] + 1u) % 7u);
                }
                edit_ms[active_zone]   = now;
            }

            if (btn & (2u | 4u)) { /* PLUS / MINUS */
                int dir = (btn & 2u) ? 1 : -1;

                if (edit_mode[active_zone] == LCD_EDIT_NONE) {
                    edit_mode[active_zone] = LCD_EDIT_TEMP;
                }
                edit_ms[active_zone] = now;

                if (edit_mode[active_zone] == LCD_EDIT_TEMP) {
                    float max_t = safety_get_soft_max_c();
                    float temp_step_c = lcd_panel_is_fahrenheit() ? (5.0f / 9.0f) : 1.0f;
                    float t = loc_set[active_zone] + ((float)dir * temp_step_c);
                    if (t < 35.0f) t = 35.0f;
                    if (t > max_t) t = max_t;
                    loc_set[active_zone] = t;
                    loc_source[active_zone] = DRY_SOURCE_MANUAL;
                } else if (edit_mode[active_zone] == LCD_EDIT_TIME) {
                    int32_t d = (int32_t)loc_dur[active_zone] + (dir * 1800); /* ±30 min */
                    if (d < 1800)  d = 1800;   /* min 0:30 */
                    if (d > 86400) d = 86400;  /* max 24:00 */
                    loc_dur[active_zone] = (uint32_t)d;
                    loc_source[active_zone] = DRY_SOURCE_MANUAL;
                } else if (edit_mode[active_zone] == LCD_EDIT_PRESET) {
                    int next = (int)loc_idx[active_zone] + dir;
                    if (next < 0) next = (int)preset_count - 1;
                    if (next >= (int)preset_count) next = 0;
                    loc_idx[active_zone] = (uint8_t)next;
                    const dryer_preset_t *preset = &presets[loc_idx[active_zone]];
                    loc_set[active_zone] = preset->target_c;
                    loc_dur[active_zone] = preset->duration_s;
                    loc_rh_finish[active_zone] = preset->rh_finish_enabled;
                    loc_rh_target[active_zone] = preset->rh_target_pct;
                    loc_continuous[active_zone] = preset->keep_dry;
                    loc_source[active_zone] = DRY_SOURCE_PRESET;
                } else if (edit_mode[active_zone] == LCD_EDIT_RH_FINISH) {
                    loc_rh_finish[active_zone] = (dir > 0);
                    if (!loc_rh_finish[active_zone]) loc_continuous[active_zone] = false;
                } else if (edit_mode[active_zone] == LCD_EDIT_RH_TARGET) {
                    float rh = loc_rh_target[active_zone] + (float)dir;
                    if (rh < RH_FINISH_MIN_PCT) rh = RH_FINISH_MIN_PCT;
                    if (rh > RH_FINISH_MAX_PCT) rh = RH_FINISH_MAX_PCT;
                    loc_rh_target[active_zone] = rh;
                } else if (edit_mode[active_zone] == LCD_EDIT_CONTINUOUS) {
                    loc_continuous[active_zone] = (dir > 0);
                    if (loc_continuous[active_zone]) loc_rh_finish[active_zone] = true;
                } else if (edit_mode[active_zone] == LCD_EDIT_UNIT) {
                    bool f = !lcd_panel_is_fahrenheit();
                    lcd_panel_set_fahrenheit(f);
                    nv_store_mark_dirty(now);
                    if (state.link_ok) {
                        uart0_send_line(f ? "BTN UNIT F\n" : "BTN UNIT C\n");
                    }
                } else if (edit_mode[active_zone] == LCD_EDIT_LANG) {
                    int nl = (int)lcd_panel_get_language() + dir;
                    if (nl < 0) nl = 7;
                    if (nl > 7) nl = 0;
                    lcd_panel_set_language((lcd_language_t)nl);
                    nv_store_mark_dirty(now);
                    if (state.link_ok) {
                        char lcmd[20];
                        snprintf(lcmd, sizeof(lcmd), "BTN LANG %s\n", LANG_CODES[nl]);
                        uart0_send_line(lcmd);
                    }
                }

                /* Pokud komora už běží a neupravujeme systémové menu, propis změnu */
                if (running && edit_mode[active_zone] != LCD_EDIT_UNIT &&
                    edit_mode[active_zone] != LCD_EDIT_LANG) {
                    if (state.link_ok) {
                        send_btn_apply(active_zone, loc_set[active_zone], loc_dur[active_zone],
                                       loc_rh_finish[active_zone], loc_rh_target[active_zone],
                                       loc_source[active_zone], loc_continuous[active_zone]);
                    } else {
                        if (safety_start_cycle(&state, active_zone, loc_set[active_zone],
                                               loc_dur[active_zone], true,
                                               loc_rh_finish[active_zone],
                                               loc_rh_target[active_zone])) {
                            safety_set_cycle_source(&state, active_zone, loc_source[active_zone]);
                            safety_set_cycle_continuous(&state, active_zone, loc_continuous[active_zone]);
                        }
                    }
                }
            }

            if (btn & 16u) { /* Dlouhý PA5 / gear: Start / Stop */
                edit_mode[active_zone] = LCD_EDIT_NONE;
                if (running) {
                    if (state.link_ok) {
                        send_btn_stop(active_zone);
                    } else {
                        safety_stop_zone(&state, active_zone, FAULT_NONE);
                    }
                } else {
                    if (state.link_ok) {
                        send_btn_apply(active_zone, loc_set[active_zone], loc_dur[active_zone],
                                       loc_rh_finish[active_zone], loc_rh_target[active_zone],
                                       loc_source[active_zone], loc_continuous[active_zone]);
                    } else {
                        if (safety_start_cycle(&state, active_zone, loc_set[active_zone],
                                               loc_dur[active_zone], true,
                                               loc_rh_finish[active_zone],
                                               loc_rh_target[active_zone])) {
                            safety_set_cycle_source(&state, active_zone, loc_source[active_zone]);
                            safety_set_cycle_continuous(&state, active_zone, loc_continuous[active_zone]);
                        }
                    }
                }
            }

            lcd_panel_select_zone(active_zone, now);
            lcd_panel_set_edit(active_zone, edit_mode[active_zone],
                               loc_set[active_zone], loc_dur[active_zone],
                               loc_rh_finish[active_zone], loc_rh_target[active_zone],
                               loc_continuous[active_zone],
                               presets[loc_idx[active_zone]].label);
        }

        /* Ukončení blikání po 5 s nečinnosti */
        for (uint8_t i = 0u; i < 2u; i++) {
            if (edit_mode[i] != LCD_EDIT_NONE && (now - edit_ms[i]) >= 5000u) {
                edit_mode[i] = LCD_EDIT_NONE;
                lcd_panel_set_edit(i, LCD_EDIT_NONE, loc_set[i], loc_dur[i],
                                   loc_rh_finish[i], loc_rh_target[i],
                                   loc_continuous[i],
                                   presets[loc_idx[i]].label);
            }
        }

        if (nv_store_should_flush(now)) {
            flush_nv_store(presets, preset_count);
        }

        if ((now - last_1s) >= 1000u) {
            last_1s += 1000u;
            if (!state.standby || (++standby_sensor_div >= 10u)) {
                standby_sensor_div = 0u;
                sensors_poll(&state);
            }
            safety_tick_1s(&state);
        }

        safety_evaluate(&state, now);
        if (state.standby != prev_standby) {
            prev_standby = state.standby;
            hw_set_lcd_power(!state.standby);
            if (!state.standby) {
                lcd_panel_init_start(now);
            }
            standby_sensor_div = 0u;
        }
        if (state.standby) {
            __WFI();
        } else {
            lcd_panel_tick(&state, now);
        }
    }
}
