#pragma once
#include <stdint.h>
#include <stdbool.h>

typedef enum {
    FAULT_NONE = 0,
    FAULT_WATCHDOG,
    FAULT_TTL_EXPIRED,
    FAULT_OVERTEMP,
    FAULT_SENSOR
} fault_code_t;

typedef struct {
    float target_c;
    float temp_c;
    float rh_pct;
    int16_t ntc_decic;         /* 0.1 °C nebo NTC_FAULT_RAW */
    bool ntc_fault;
    bool ntc_overtemp;
    bool sensor_ok;
    uint32_t ttl_remaining_s;
    bool ptc_on;
    bool fan_on;
    fault_code_t fault;
} zone_state_t;

typedef struct {
    zone_state_t z[2];         /* [0] = L_Box, [1] = R_Box */
    uint32_t boot_ms;
    uint32_t last_ping_ms;
    bool ntc_armed;
    bool link_ok;
} dryer_state_t;

void hw_set_ptc(uint8_t mask);
void hw_set_fans(uint8_t mask);

void safety_init(dryer_state_t *st, uint32_t now_ms);
void safety_on_ping(dryer_state_t *st, uint32_t now_ms);
void safety_set_high_temp(bool en);
float safety_get_soft_max_c(void);
bool safety_is_high_temp(void);
void safety_set_zone(dryer_state_t *st, uint8_t ch, float target_c, uint32_t ttl_s, bool fan_on, uint32_t now_ms);
void safety_stop_zone(dryer_state_t *st, uint8_t ch, fault_code_t reason);
void safety_stop_all(dryer_state_t *st, fault_code_t reason);
void safety_tick_1s(dryer_state_t *st);
void safety_evaluate(dryer_state_t *st, uint32_t now_ms);
