#pragma once
#include <stdint.h>
#include <stdbool.h>

typedef enum {
    FAULT_NONE = 0,
    FAULT_WATCHDOG,
    FAULT_TTL_EXPIRED,
    FAULT_OVERTEMP,
    FAULT_SENSOR,
    FAULT_RH_TIMEOUT,
    FAULT_PREHEAT_TIMEOUT,
    FAULT_HEATER_NO_RISE,
    FAULT_HEATER_STUCK_ON
} fault_code_t;

typedef enum {
    DRY_CYCLE_IDLE = 0,
    DRY_CYCLE_PREHEAT,
    DRY_CYCLE_TIMED,
    DRY_CYCLE_RH_FINISH,
    DRY_CYCLE_HOLD
} dry_cycle_phase_t;

typedef enum {
    DRY_SOURCE_PRESET = 0,
    DRY_SOURCE_MANUAL = 1,
    DRY_SOURCE_PRINT  = 2
} dry_cycle_source_t;

typedef struct {
    float target_c;
    float temp_c;
    float raw_temp_c;
    float rh_pct;
    int16_t ntc_decic;         /* 0.1 °C nebo NTC_FAULT_RAW */
    bool ntc_fault;
    bool ntc_overtemp;
    bool sensor_ok;
    bool aht_valid;
    bool rh_valid;
    uint32_t ttl_remaining_s;
    bool ptc_on;
    bool ptc_active;
    bool fan_requested;
    bool fan_on;
    fault_code_t fault;
} zone_state_t;

typedef struct {
    dry_cycle_phase_t phase;
    uint32_t duration_s;
    uint32_t remaining_s;
    uint32_t preheat_timeout_s;
    uint32_t target_stable_s;
    uint32_t rh_stable_s;
    uint32_t rh_resume_s;
    uint32_t rh_extension_remaining_s;
    float rh_target_pct;
    bool rh_finish_enabled;
    bool continuous;
    dry_cycle_source_t source;
} dry_cycle_state_t;

typedef struct {
    zone_state_t z[2];         /* [0] = L_Box, [1] = R_Box */
    dry_cycle_state_t cycle[2];
    uint32_t boot_ms;
    uint32_t now_ms;
    uint32_t last_ping_ms;
    float sensor_temp_offset_c[2];
    float sensor_rh_offset_pct[2];
    bool ntc_armed;
    bool link_ok;
    bool standby;
} dryer_state_t;

void hw_set_ptc(uint8_t mask);
void hw_set_fans(uint8_t mask);

void safety_init(dryer_state_t *st, uint32_t now_ms);
void safety_on_ping(dryer_state_t *st, uint32_t now_ms);
void safety_set_high_temp(bool en);
void safety_set_standby(dryer_state_t *st, bool en);
float safety_get_soft_max_c(void);
bool safety_is_high_temp(void);
bool safety_set_sensor_calibration(dryer_state_t *st, uint8_t ch,
                                   float temp_offset_c, float rh_offset_pct);
bool safety_start_cycle(dryer_state_t *st, uint8_t ch, float target_c,
                        uint32_t duration_s, bool fan_on,
                        bool rh_finish_enabled, float rh_target_pct);
void safety_set_cycle_source(dryer_state_t *st, uint8_t ch, dry_cycle_source_t source);
void safety_set_cycle_continuous(dryer_state_t *st, uint8_t ch, bool continuous);
bool safety_set_rh_hold_cfg(uint32_t pause_stable_s, float hysteresis_pct,
                            uint32_t resume_stable_s);
void safety_get_rh_hold_cfg(uint32_t *pause_stable_s, float *hysteresis_pct,
                            uint32_t *resume_stable_s);
void safety_set_zone(dryer_state_t *st, uint8_t ch, float target_c, uint32_t ttl_s, bool fan_on, uint32_t now_ms);
void safety_stop_zone(dryer_state_t *st, uint8_t ch, fault_code_t reason);
void safety_stop_all(dryer_state_t *st, fault_code_t reason);
void safety_tick_1s(dryer_state_t *st);
void safety_evaluate(dryer_state_t *st, uint32_t now_ms);
