#include <assert.h>
#include <stdio.h>
#include "safety.h"
#include "dryer_config.h"

static uint8_t g_last_ptc_mask = 0u;
static uint8_t g_last_fan_mask = 0u;

void hw_set_ptc(uint8_t mask) { g_last_ptc_mask = mask; }
void hw_set_fans(uint8_t mask) { g_last_fan_mask = mask; }

static void tick_n(dryer_state_t *st, uint32_t seconds) {
    for (uint32_t i = 0u; i < seconds; i++) {
        st->now_ms += 1000u;
        safety_tick_1s(st);
        safety_evaluate(st, st->now_ms);
    }
}

static void init_sensor_ok(dryer_state_t *st, uint8_t ch, float temp_c, float rh_pct) {
    zone_state_t *z = &st->z[ch];
    z->sensor_ok = true;
    z->aht_valid = true;
    z->rh_valid = true;
    z->temp_c = temp_c;
    z->raw_temp_c = temp_c;
    z->rh_pct = rh_pct;
    z->ntc_decic = (int16_t)(temp_c * 10.0f);
    z->ntc_fault = false;
    z->ntc_overtemp = false;
}

static void test_rh_cfg_validation(void) {
    assert(!safety_set_rh_hold_cfg(10u, 5.0f, 30u));
    assert(!safety_set_rh_hold_cfg(300u, 0.5f, 30u));
    assert(!safety_set_rh_hold_cfg(300u, 25.0f, 30u));
    assert(!safety_set_rh_hold_cfg(300u, 5.0f, 5u));
    assert(safety_set_rh_hold_cfg(60u, 5.0f, 15u));
}

static void test_hold_and_resume_timed(void) {
    dryer_state_t st;
    safety_init(&st, 1000u);
    init_sensor_ok(&st, 0u, 60.0f, 18.0f);
    st.now_ms = 7000u;
    safety_evaluate(&st, st.now_ms);
    assert(st.ntc_armed);

    assert(safety_set_rh_hold_cfg(60u, 5.0f, 15u));
    assert(safety_start_cycle(&st, 0u, 60.0f, 600u, true, true, 20.0f));
    safety_set_cycle_source(&st, 0u, DRY_SOURCE_MANUAL);
    assert(st.cycle[0].phase == DRY_CYCLE_PREHEAT);
    assert(st.cycle[0].source == DRY_SOURCE_MANUAL);

    /* 30 s stable at target -> TIMED */
    tick_n(&st, 30u);
    assert(st.cycle[0].phase == DRY_CYCLE_TIMED);

    /* 60 s at RH=18% (<= 20%) -> HOLD, PTC off */
    tick_n(&st, 60u);
    assert(st.cycle[0].phase == DRY_CYCLE_HOLD);
    assert(!st.z[0].ptc_active);
    assert((g_last_ptc_mask & 1u) == 0u);
    uint32_t rem_at_hold = st.cycle[0].remaining_s;
    assert(rem_at_hold < 600u);

    /* RH rises to 24% (< 25%) -> stays in HOLD */
    st.z[0].rh_pct = 24.0f;
    tick_n(&st, 20u);
    assert(st.cycle[0].phase == DRY_CYCLE_HOLD);
    assert(st.cycle[0].remaining_s < rem_at_hold);

    /* RH rises to 25% for 15 s -> resumes PREHEAT */
    st.z[0].rh_pct = 25.0f;
    tick_n(&st, 15u);
    assert(st.cycle[0].phase == DRY_CYCLE_PREHEAT);

    /* Return to dry and let timer expire while in HOLD -> stops cleanly */
    st.z[0].rh_pct = 18.0f;
    tick_n(&st, 30u);
    assert(st.cycle[0].phase == DRY_CYCLE_TIMED);
    tick_n(&st, 60u);
    assert(st.cycle[0].phase == DRY_CYCLE_HOLD);
    tick_n(&st, st.cycle[0].remaining_s + 1u);
    assert(st.cycle[0].phase == DRY_CYCLE_IDLE);
    assert(st.z[0].fault == FAULT_NONE);
}

static void test_continuous_never_expires_and_overtemp_stops(void) {
    dryer_state_t st;
    safety_init(&st, 1000u);
    init_sensor_ok(&st, 1u, 60.0f, 18.0f);
    st.now_ms = 7000u;
    safety_evaluate(&st, st.now_ms);

    assert(safety_set_rh_hold_cfg(30u, 5.0f, 10u));
    assert(safety_start_cycle(&st, 1u, 60.0f, 120u, true, true, 20.0f));
    safety_set_cycle_source(&st, 1u, DRY_SOURCE_PRINT);
    safety_set_cycle_continuous(&st, 1u, true);

    tick_n(&st, 30u);
    assert(st.cycle[1].phase == DRY_CYCLE_TIMED);
    assert(st.cycle[1].remaining_s == 120u);

    tick_n(&st, 30u);
    assert(st.cycle[1].phase == DRY_CYCLE_HOLD);
    tick_n(&st, 300u);
    assert(st.cycle[1].phase == DRY_CYCLE_HOLD);
    assert(st.cycle[1].remaining_s == 120u);

    /* Overtemp must still stop even during HOLD */
    st.z[1].raw_temp_c = 90.0f;
    safety_evaluate(&st, st.now_ms);
    assert(st.cycle[1].phase == DRY_CYCLE_IDLE);
    assert(st.z[1].fault == FAULT_OVERTEMP);
}

int main(void) {
    test_rh_cfg_validation();
    test_hold_and_resume_timed();
    test_continuous_never_expires_and_overtemp_stops();
    printf("All safety.c host tests passed!\n");
    return 0;
}
