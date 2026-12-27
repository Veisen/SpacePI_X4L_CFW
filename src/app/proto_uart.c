#include "proto_uart.h"
#include "dryer_config.h"
#include "lcd_panel.h"
#include <stdio.h>
#include <string.h>

__attribute__((weak)) void uart0_send_line(const char *s) { (void)s; }

void proto_uart_feed_line(const char *line, dryer_state_t *st, uint32_t now_ms) {
    char out[160];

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
        if (sscanf(line + 5, "%u %f %u %u", &ch, &target, &ttl, &fan) >= 2 && ch < 2u) {
            safety_set_zone(st, (uint8_t)ch, target, ttl, fan != 0u, now_ms);
            uart0_send_line("OK SETZ\n");
        } else {
            uart0_send_line("ERR SETZ\n");
        }
        return;
    }

    if (strncmp(line, "STAT", 4) == 0) {
        const zone_state_t *l = &st->z[0];
        const zone_state_t *r = &st->z[1];
        snprintf(out, sizeof(out),
                 "STAT L=%.1f,%.1f,%.1f,%lu,%u,%u,%u,%d R=%.1f,%.1f,%.1f,%lu,%u,%u,%u,%d LINK=%u\n",
                 l->temp_c, l->rh_pct, l->target_c, (unsigned long)l->ttl_remaining_s,
                 l->ptc_on ? 1u : 0u, l->fan_on ? 1u : 0u, (unsigned int)l->fault, (int)l->ntc_decic,
                 r->temp_c, r->rh_pct, r->target_c, (unsigned long)r->ttl_remaining_s,
                 r->ptc_on ? 1u : 0u, r->fan_on ? 1u : 0u, (unsigned int)r->fault, (int)r->ntc_decic,
                 st->link_ok ? 1u : 0u);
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
            uart0_send_line("OK UNIT F\n");
        } else {
            lcd_panel_set_fahrenheit(false);
            uart0_send_line("OK UNIT C\n");
        }
        return;
    }

    if (strncmp(line, "HITEMP ", 7) == 0) {
        bool en = (line[7] == '1');
        safety_set_high_temp(en);
        uart0_send_line(en ? "OK HITEMP 1\n" : "OK HITEMP 0\n");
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
