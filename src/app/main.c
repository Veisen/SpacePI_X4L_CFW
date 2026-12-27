#include <stdio.h>
#include "dryer_config.h"
#include "safety.h"
#include "sensors.h"
#include "lcd_panel.h"
#include "proto_uart.h"

extern void hw_init(void);
extern uint32_t millis_now(void);
extern int uart0_read_line(char *buf, int max_len);
extern uint8_t hw_buttons_poll(uint32_t now_ms);
extern void uart0_send_line(const char *s);
extern void hw_watchdog_init(void);
extern void hw_watchdog_feed(void);

static void send_btn_apply(uint8_t ch, float temp_c, uint32_t dur_s) {
    char cmd[48];
    snprintf(cmd, sizeof(cmd), "BTN APPLY %u %.1f %lu\n",
             (unsigned int)ch, temp_c, (unsigned long)dur_s);
    uart0_send_line(cmd);
}

static void send_btn_stop(uint8_t ch) {
    char cmd[24];
    snprintf(cmd, sizeof(cmd), "BTN STOP %u\n", (unsigned int)ch);
    uart0_send_line(cmd);
}

int main(void) {
    dryer_state_t state;
    char line[96];

    static const float    loc_t[4]   = { 50.0f, 60.0f, 65.0f, 70.0f };
    static const uint32_t loc_ttl[4] = { 14400u, 21600u, 21600u, 28800u };

    uint8_t         loc_idx[2]   = { 0u, 0u };
    float           loc_set[2]   = { 50.0f, 50.0f };
    uint32_t        loc_dur[2]   = { 14400u, 14400u };
    lcd_edit_mode_t edit_mode[2] = { LCD_EDIT_NONE, LCD_EDIT_NONE };
    uint32_t        edit_ms[2]   = { 0u, 0u };

#ifdef USE_BOOTLOADER
    SCB->VTOR = APP_BASE_ADDR;
#endif

    hw_init();
    uint32_t now = millis_now();
    safety_init(&state, now);
    lcd_panel_init_start(now);

    uint32_t last_1s = now;
    uint8_t active_zone = 0u;
    hw_watchdog_init();

    for (;;) {
        hw_watchdog_feed();
        now = millis_now();

        if (uart0_read_line(line, sizeof(line)) > 0) {
            proto_uart_feed_line(line, &state, now);
        }

        uint8_t btn = hw_buttons_poll(now);
        if (btn != 0u) {
            if (btn & 1u) { /* Krátký PA2: přepnutí L / R */
                if (edit_mode[active_zone] != LCD_EDIT_NONE) {
                    edit_mode[active_zone] = LCD_EDIT_NONE;
                    lcd_panel_set_edit(active_zone, LCD_EDIT_NONE,
                                       loc_set[active_zone], loc_dur[active_zone]);
                }
                active_zone ^= 1u;
                lcd_panel_select_zone(active_zone, now);
            }

            zone_state_t *z = &state.z[active_zone];
            bool running = (z->target_c > 1.0f && z->ttl_remaining_s > 0u);

            /* Před vstupem do editace běžící komory převezmi aktuální cíl z UI */
            if ((btn & (2u | 4u | 8u)) && edit_mode[active_zone] == LCD_EDIT_NONE && running) {
                loc_set[active_zone] = z->target_c;
                if (!state.link_ok) {
                    /* V online režimu je ttl_remaining_s jen 120s lease z ESP32, proto nekopírujeme */
                    loc_dur[active_zone] = z->ttl_remaining_s;
                }
            }

            if (btn & 8u) { /* SET: cykluje NONE -> TEMP -> TIME -> PRESET -> NONE */
                edit_mode[active_zone] = (lcd_edit_mode_t)((edit_mode[active_zone] + 1u) % 4u);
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
                    float t = loc_set[active_zone] + (float)dir;
                    if (t < 35.0f) t = 35.0f;
                    if (t > max_t) t = max_t;
                    loc_set[active_zone] = t;
                } else if (edit_mode[active_zone] == LCD_EDIT_TIME) {
                    int32_t d = (int32_t)loc_dur[active_zone] + (dir * 1800); /* ±30 min */
                    if (d < 1800)  d = 1800;   /* min 0:30 */
                    if (d > 86400) d = 86400;  /* max 24:00 */
                    loc_dur[active_zone] = (uint32_t)d;
                } else if (edit_mode[active_zone] == LCD_EDIT_PRESET) {
                    loc_idx[active_zone] = (uint8_t)((loc_idx[active_zone] + 4 + dir) % 4);
                    loc_set[active_zone] = loc_t[loc_idx[active_zone]];
                    loc_dur[active_zone] = loc_ttl[loc_idx[active_zone]];
                }

                /* Pokud komora už běží, propis změnu hned (do ESP32 nebo lokálně) */
                if (running) {
                    if (state.link_ok) {
                        send_btn_apply(active_zone, loc_set[active_zone], loc_dur[active_zone]);
                    } else {
                        z->target_c        = loc_set[active_zone];
                        z->ttl_remaining_s = loc_dur[active_zone];
                    }
                }
            }

            if (btn & 16u) { /* Dlouhý PA2: Start / Stop */
                edit_mode[active_zone] = LCD_EDIT_NONE;
                if (running) {
                    if (state.link_ok) {
                        send_btn_stop(active_zone);
                    } else {
                        z->target_c        = 0.0f;
                        z->ttl_remaining_s = 0u;
                        z->fan_on          = false;
                        z->fault           = FAULT_NONE;
                    }
                } else {
                    if (state.link_ok) {
                        send_btn_apply(active_zone, loc_set[active_zone], loc_dur[active_zone]);
                    } else {
                        z->fault           = FAULT_NONE;
                        z->target_c        = loc_set[active_zone];
                        z->ttl_remaining_s = loc_dur[active_zone];
                        z->fan_on          = true;
                    }
                }
            }

            lcd_panel_select_zone(active_zone, now);
            lcd_panel_set_edit(active_zone, edit_mode[active_zone],
                               loc_set[active_zone], loc_dur[active_zone]);
        }

        /* Ukončení blikání po 5 s nečinnosti */
        for (uint8_t i = 0u; i < 2u; i++) {
            if (edit_mode[i] != LCD_EDIT_NONE && (now - edit_ms[i]) >= 5000u) {
                edit_mode[i] = LCD_EDIT_NONE;
                lcd_panel_set_edit(i, LCD_EDIT_NONE, loc_set[i], loc_dur[i]);
            }
        }

        if ((now - last_1s) >= 1000u) {
            last_1s += 1000u;
            sensors_poll(&state);
            safety_tick_1s(&state);
        }

        safety_evaluate(&state, now);
        lcd_panel_tick(&state, now);
    }
}
