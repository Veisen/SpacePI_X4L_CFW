#include "safety.h"
#include "dryer_config.h"
#include <stdlib.h>

/* ============================================================================
 * 1:1 Creality Space Pi X4L inkrementální PID + 4-stavový automat
 * Konstanty z originálního FW: Kp=0.02, Ki=0.0018, Kd=-0.96, perioda=2 s
 * ============================================================================ */
#define PID_KP              0.02f
#define PID_KI              0.0018f
#define PID_KD              -0.96f
#define PID_PWM_MAX         800
#define PID_PWM_INIT_S1     200
#define PID_PREHEAT_RATIO   0.85f
#define PID_INT_RANGE       50      /* +-5.0 C v desetinach C */
#define PID_DEADBAND        5       /* +-0.5 C */
#define NTC_MAX_LIMIT       1180    /* 118.0 C (0x49c) */
#define CREALITY_OFFSET_C   2       /* -2 C kompenzace z FUN_08001118 */

typedef enum {
    PID_STATE_OFF       = 0,
    PID_STATE_NTC_RAMP  = 1,
    PID_STATE_MAINTAIN  = 2,
    PID_STATE_PREHEAT   = 3,
    PID_STATE_OVERSHOOT = 4
} pid_state_t;

typedef struct {
    pid_state_t state;
    uint8_t     target_c;
    int16_t     pid_setpoint;
    int16_t     prev_temp[3];
    int16_t     last_err;
    int16_t     last_dtemp;

    float       integral;
    float       last_pi;
    int32_t     pwm;            /* 0..800 (0..80 % stridy) */
    bool        first_s1_step;

    int16_t     hist_box[8];
    uint8_t     s1_stalled_flag;
    uint8_t     s1_cross_cnt;

    uint8_t     trend;          /* 0=sideway, 1=rise, 2=decline */
    uint8_t     rise_cnt;
    uint8_t     fall_cnt;
    uint8_t     reached_target;
    uint8_t     cross_cnt;
    int16_t     last_box_temp;
    int16_t     trend_dtemp_acc;
    bool        started_below;
} pid_zone_t;

static pid_zone_t s_pid[2];
static uint8_t    s_pid_div = 0u;
static uint32_t   s_pwm_win_ms = 0u;

static bool  s_hi_temp       = false;
static float s_soft_max_c    = SOFT_TEMP_MAX_C;
static float s_hard_cutoff_c = HARD_CUTOFF_C;

void safety_set_high_temp(bool en) {
    s_hi_temp       = en;
    s_soft_max_c    = en ? SOFT_TEMP_OVERRIDE_C   : SOFT_TEMP_MAX_C;
    s_hard_cutoff_c = en ? HARD_CUTOFF_OVERRIDE_C : HARD_CUTOFF_C;
}

float safety_get_soft_max_c(void) {
    return s_soft_max_c;
}

bool safety_is_high_temp(void) {
    return s_hi_temp;
}

static void pid_reset(pid_zone_t *p) {
    p->state = PID_STATE_OFF;
    p->target_c = 0u;
    p->pwm = 0;
    p->integral = 0.0f;
    p->first_s1_step = true;
}

static void pid_enter_control(pid_zone_t *p, int mode, int16_t ntc_dC, int16_t box_dC) {
    int16_t ntc_offset = (p->target_c < 68u) ? 200 : 300;
    int16_t target_dC  = (int16_t)p->target_c * 10;

    if (mode == 2 || (mode != 1 && box_dC >= target_dC - 40)) {
        p->state = PID_STATE_MAINTAIN;
        p->pid_setpoint = target_dC;
        p->prev_temp[0] = p->prev_temp[1] = p->prev_temp[2] = box_dC;
    } else {
        p->state = PID_STATE_NTC_RAMP;
        p->pid_setpoint = target_dC + ntc_offset;
        p->prev_temp[0] = p->prev_temp[1] = p->prev_temp[2] = ntc_dC;
        p->s1_stalled_flag = 0u;
        for (int i = 0; i < 8; i++) p->hist_box[i] = box_dC;
    }

    p->last_err        = p->pid_setpoint - p->prev_temp[0];
    p->last_dtemp      = 0;
    p->integral        = 0.0f;
    p->last_pi         = 0.0f;
    p->trend           = 0u;
    p->rise_cnt        = 0u;
    p->fall_cnt        = 0u;
    p->reached_target  = 0u;
    p->cross_cnt       = 0u;
    p->trend_dtemp_acc = 1;
    p->s1_cross_cnt    = 0u;
    p->started_below   = (box_dC < target_dC);
}

static int32_t pid_trend_damper(pid_zone_t *p, int16_t sp, int16_t temp, int16_t dtemp) {
    int32_t corr = 0;
    int16_t diff = temp - sp;

    if (p->reached_target) {
        if ((sp < p->last_box_temp) != (sp < temp)) p->cross_cnt++;
        p->last_box_temp = temp;
    }

    if (p->trend == 0u) {
        if (dtemp > 0) {
            if (++p->rise_cnt > 1u) {
                p->trend = 1u; p->rise_cnt = p->fall_cnt = 0u; p->trend_dtemp_acc = 0;
                if (p->reached_target && temp > sp + 5) {
                    corr = -6 - (diff / 5);
                    if (p->cross_cnt > 2u) corr = (corr * 3) / 2;
                    if (corr < -12) corr = -12;
                }
            }
        } else if (dtemp < 0) {
            if (++p->fall_cnt > 1u) {
                p->trend = 2u; p->rise_cnt = p->fall_cnt = 0u; p->trend_dtemp_acc = 0;
                if (p->reached_target && temp < sp - 5) {
                    corr = 6 + ((sp - temp) / 5);
                    if (p->cross_cnt > 2u) corr = (corr * 3) / 2;
                    if (corr > 12) corr = 12;
                }
            }
        } else {
            if (temp > sp + 5) corr = -2;
            else if (temp < sp - 5) corr = 2;
        }
    } else if (p->trend == 1u) {
        if (dtemp > 0) {
            if (temp > sp - 20 && temp < sp) {
                corr = (int32_t)(((float)dtemp * 2.0f / (float)(sp - temp)) * -6.0f);
                if (corr < -12) corr = -12;
                if (corr > 0) corr = 0;
            } else if (temp > sp && temp < sp + 20) {
                float k = (temp < sp + 10) ? 0.5f : 1.0f;
                corr = (int32_t)((float)dtemp * k * -6.0f);
                if (corr < -12) corr = -12;
            } else if (p->reached_target && temp > sp + 5) {
                p->trend_dtemp_acc += dtemp;
                if (p->trend_dtemp_acc > 1) {
                    corr = (p->trend_dtemp_acc / 2) * ((p->cross_cnt > 2u) ? -9 : -6);
                    if (corr < -24) corr = -24;
                    p->trend_dtemp_acc %= 2;
                }
            }
        } else if (dtemp < 0) {
            if (++p->fall_cnt > 1u) { p->trend = 2u; p->rise_cnt = p->fall_cnt = 0u; }
            p->trend_dtemp_acc = 0;
        } else {
            p->trend = 0u; p->rise_cnt = p->fall_cnt = 0u;
        }
    } else if (p->trend == 2u) {
        if (dtemp < 0) {
            if (temp > sp && temp < sp + 20) {
                corr = (int32_t)(((float)(-dtemp) * 2.0f / (float)diff) * 6.0f);
                if (corr > 6) corr = 6;
            } else if (p->reached_target && temp < sp - 5) {
                p->trend_dtemp_acc += dtemp;
                if (p->trend_dtemp_acc < -1) {
                    corr = (-p->trend_dtemp_acc / 2) * ((p->cross_cnt > 2u) ? 9 : 6);
                    if (corr > 24) corr = 24;
                    p->trend_dtemp_acc %= 2;
                }
            }
        } else if (dtemp > 0) {
            if (++p->rise_cnt > 1u) { p->trend = 1u; p->rise_cnt = p->fall_cnt = 0u; }
            p->trend_dtemp_acc = 0;
        } else {
            p->trend = 0u; p->rise_cnt = p->fall_cnt = 0u;
        }
    }

    if (p->reached_target && abs(diff) <= 10) p->cross_cnt = 0u;
    return corr;
}

static void pid_step(pid_zone_t *p, int16_t sp, int16_t temp) {
    int16_t err   = sp - temp;
    int16_t dtemp = temp - p->prev_temp[0];

    if (p->state == PID_STATE_NTC_RAMP && p->s1_cross_cnt < 2u) {
        if ((p->last_err < 0 && err > 0) || (p->last_err > 0 && err < 0)) {
            p->s1_cross_cnt++;
        }
    }

    if (abs(err) > PID_INT_RANGE || abs(err) <= PID_DEADBAND) {
        p->integral = 0.0f;
    } else {
        p->integral += (float)err;
    }

    float p_term = PID_KP * (float)err;
    float i_term = (p->integral != 0.0f) ? (PID_KI * p->integral) : 0.0f;
    float d_term = PID_KD * (float)dtemp;
    int32_t damper = (p->state == PID_STATE_MAINTAIN) ? pid_trend_damper(p, sp, temp, dtemp) : 0;

    p->prev_temp[2] = p->prev_temp[1];
    p->prev_temp[1] = p->prev_temp[0];
    p->prev_temp[0] = temp;
    p->last_err     = err;
    p->last_dtemp   = dtemp;
    p->last_pi      = p_term + i_term;

    if (!p->reached_target) {
        if ((p->started_below && temp >= sp - 20) || (!p->started_below && temp <= sp + 20)) {
            p->reached_target = 1u;
        }
    }

    int32_t next_pwm = p->pwm + (int32_t)(p_term + d_term + i_term) + damper;
    if (p->first_s1_step && p->state == PID_STATE_NTC_RAMP) {
        p->first_s1_step = false;
        next_pwm = PID_PWM_INIT_S1;
    }

    if (next_pwm < 0) next_pwm = 0;
    if (next_pwm > PID_PWM_MAX) next_pwm = PID_PWM_MAX;
    p->pwm = next_pwm;
}

static void pid_start(pid_zone_t *p, uint8_t target_c, int16_t ntc_dC, int16_t box_dC) {
    p->target_c = target_c;
    p->first_s1_step = true;
    if ((float)box_dC >= (float)((int32_t)target_c * 10) * PID_PREHEAT_RATIO) {
        pid_enter_control(p, 0, ntc_dC, box_dC);
    } else {
        p->state = PID_STATE_PREHEAT;
        p->pwm = PID_PWM_MAX;
    }
}

static void pid_tick_2s(pid_zone_t *p, int16_t ntc_dC, int16_t box_dC) {
    int16_t target_dC = (int16_t)p->target_c * 10;

    switch (p->state) {
        case PID_STATE_PREHEAT: {
            int16_t ntc_lim = ((p->target_c < 68u) ? 200 : 300) + target_dC - 5;
            if ((float)box_dC >= (float)target_dC * PID_PREHEAT_RATIO || ntc_dC >= ntc_lim) {
                pid_enter_control(p, 0, ntc_dC, box_dC);
            } else {
                p->pwm = PID_PWM_MAX;
            }
            break;
        }
        case PID_STATE_NTC_RAMP: {
            if (box_dC >= target_dC - 20) {
                pid_enter_control(p, 2, ntc_dC, box_dC);
                break;
            }
            int16_t rise = box_dC - p->hist_box[7];
            if (p->s1_stalled_flag == 0u) {
                if (rise > 19 || p->s1_cross_cnt == 2u) p->s1_stalled_flag = 1u;
            } else if (rise < 3) {
                if (p->pid_setpoint < NTC_MAX_LIMIT) {
                    p->pid_setpoint += 100;
                    if (p->pid_setpoint > NTC_MAX_LIMIT) p->pid_setpoint = NTC_MAX_LIMIT;
                    p->pwm <<= 1;
                    p->s1_stalled_flag = 0u;
                    p->s1_cross_cnt = 0u;
                    for (int i = 0; i < 8; i++) p->hist_box[i] = box_dC;
                }
            }
            for (int i = 7; i > 0; i--) p->hist_box[i] = p->hist_box[i - 1];
            p->hist_box[0] = box_dC;

            pid_step(p, p->pid_setpoint, ntc_dC);
            break;
        }
        case PID_STATE_MAINTAIN: {
            pid_step(p, p->pid_setpoint, box_dC);
            if (box_dC >= target_dC + 80 && p->started_below) {
                p->state = PID_STATE_OVERSHOOT;
                p->pwm = 0;
            }
            break;
        }
        case PID_STATE_OVERSHOOT: {
            p->pwm = 0;
            if (box_dC <= target_dC - 40) {
                pid_enter_control(p, 2, ntc_dC, box_dC);
            }
            break;
        }
        default:
            p->pwm = 0;
            break;
    }
}

/* ============================================================================
 * Puvodni safety vrstva + 2s softwarove PWM okno
 * ============================================================================ */
void hw_set_ptc(uint8_t mask) {
    if (mask & 0x01u) gpio_bit_set(GPIOA, PIN_PTC1_MASK);
    else              gpio_bit_reset(GPIOA, PIN_PTC1_MASK);

    if (mask & 0x02u) gpio_bit_set(GPIOA, PIN_PTC2_MASK);
    else              gpio_bit_reset(GPIOA, PIN_PTC2_MASK);
}

void hw_set_fans(uint8_t mask) {
    if (mask & 0x01u) gpio_bit_set(GPIOB, PIN_FAN1_MASK);
    else              gpio_bit_reset(GPIOB, PIN_FAN1_MASK);

    if (mask & 0x02u) gpio_bit_set(GPIOB, PIN_FAN2_MASK);
    else              gpio_bit_reset(GPIOB, PIN_FAN2_MASK);
}

static void zone_apply_outputs(const dryer_state_t *st) {
    uint8_t ptc_mask = (st->z[0].ptc_on ? 0x01u : 0u) | (st->z[1].ptc_on ? 0x02u : 0u);
    uint8_t fan_mask = (st->z[0].fan_on ? 0x01u : 0u) | (st->z[1].fan_on ? 0x02u : 0u);
    hw_set_ptc(ptc_mask);
    hw_set_fans(fan_mask);
}

void safety_init(dryer_state_t *st, uint32_t now_ms) {
    for (uint8_t ch = 0u; ch < 2u; ch++) {
        st->z[ch].target_c = 0.0f;
        st->z[ch].temp_c = 0.0f;
        st->z[ch].rh_pct = 0.0f;
        st->z[ch].ntc_decic = NTC_FAULT_RAW;
        st->z[ch].ntc_fault = false;
        st->z[ch].ntc_overtemp = false;
        st->z[ch].sensor_ok = false;
        st->z[ch].ttl_remaining_s = 0u;
        st->z[ch].ptc_on = false;
        st->z[ch].fan_on = false;
        st->z[ch].fault = FAULT_NONE;
        pid_reset(&s_pid[ch]);
    }
    s_pid_div = 0u;
    s_pwm_win_ms = now_ms;
    st->boot_ms = now_ms;
    st->last_ping_ms = now_ms;
    st->ntc_armed = false;
    st->link_ok = false;
    hw_set_ptc(0u);
    hw_set_fans(0u);
}

void safety_on_ping(dryer_state_t *st, uint32_t now_ms) {
    st->last_ping_ms = now_ms;
    st->link_ok = true;
    for (uint8_t ch = 0u; ch < 2u; ch++) {
        if (st->z[ch].fault == FAULT_WATCHDOG) {
            st->z[ch].fault = FAULT_NONE;
        }
    }
}

void safety_set_zone(dryer_state_t *st, uint8_t ch, float target_c, uint32_t ttl_s, bool fan_on, uint32_t now_ms) {
    if (ch >= 2u) return;

    zone_state_t *z = &st->z[ch];
    if (z->fault == FAULT_OVERTEMP) {
        return; /* po přehřátí vyžaduje nejprve STOP */
    }

    if (target_c < 0.0f) target_c = 0.0f;
    if (target_c > s_soft_max_c) target_c = s_soft_max_c;

    z->target_c = target_c;
    z->ttl_remaining_s = (ttl_s > 0u) ? ttl_s : DEFAULT_TTL_S;
    z->fan_on = fan_on;
    if (z->fault == FAULT_TTL_EXPIRED || z->fault == FAULT_WATCHDOG) {
        z->fault = FAULT_NONE;
    }

    st->last_ping_ms = now_ms;
    st->link_ok = true;
}

void safety_stop_zone(dryer_state_t *st, uint8_t ch, fault_code_t reason) {
    if (ch >= 2u) return;
    zone_state_t *z = &st->z[ch];
    z->target_c = 0.0f;
    z->ttl_remaining_s = 0u;
    z->ptc_on = false;
    z->fan_on = false;
    z->fault = reason;
    pid_reset(&s_pid[ch]);
    zone_apply_outputs(st);
}

void safety_stop_all(dryer_state_t *st, fault_code_t reason) {
    for (uint8_t ch = 0u; ch < 2u; ch++) {
        st->z[ch].target_c = 0.0f;
        st->z[ch].ttl_remaining_s = 0u;
        st->z[ch].ptc_on = false;
        st->z[ch].fan_on = false;
        st->z[ch].fault = reason;
        pid_reset(&s_pid[ch]);
    }
    hw_set_ptc(0u);
    hw_set_fans(0u);
}

void safety_tick_1s(dryer_state_t *st) {
    for (uint8_t ch = 0u; ch < 2u; ch++) {
        if (st->z[ch].ttl_remaining_s > 0u) {
            st->z[ch].ttl_remaining_s--;
            if (st->z[ch].ttl_remaining_s == 0u) {
                safety_stop_zone(st, ch, FAULT_TTL_EXPIRED);
            }
        }
    }

    /* 2s PID smycka (1:1 s Creality) */
    if (++s_pid_div >= 2u) {
        s_pid_div = 0u;
        for (uint8_t ch = 0u; ch < 2u; ch++) {
            zone_state_t *z = &st->z[ch];
            if (!z->sensor_ok || z->ntc_overtemp || z->temp_c >= s_hard_cutoff_c ||
                z->target_c <= 1.0f || z->ttl_remaining_s == 0u) {
                pid_reset(&s_pid[ch]);
                continue;
            }

            int16_t raw_t = (int16_t)(z->target_c + 0.5f) - CREALITY_OFFSET_C;
            if (raw_t < 20) raw_t = 20;
            uint8_t eff_target = (uint8_t)raw_t;

            int16_t box_dC = (int16_t)(z->temp_c * 10.0f + 0.5f);
            int16_t ntc_dC = z->ntc_decic;

            if (s_pid[ch].state == PID_STATE_OFF || s_pid[ch].target_c != eff_target) {
                pid_start(&s_pid[ch], eff_target, ntc_dC, box_dC);
            } else {
                pid_tick_2s(&s_pid[ch], ntc_dC, box_dC);
            }
        }
    }
}

void safety_evaluate(dryer_state_t *st, uint32_t now_ms) {
    if (!st->ntc_armed && (now_ms - st->boot_ms) >= NTC_ARM_DELAY_MS) {
        st->ntc_armed = true;
    }

    /* Ztráta ESP32 už neshazuje běžící sušení — jen přepne na lokální ovládání */
    if ((now_ms - st->last_ping_ms) > PING_TIMEOUT_MS) {
        st->link_ok = false;
    }

    uint32_t win_pos = now_ms - s_pwm_win_ms;
    if (win_pos >= 2000u) {
        s_pwm_win_ms = now_ms;
        win_pos = 0u;
    }

    for (uint8_t ch = 0u; ch < 2u; ch++) {
        zone_state_t *z = &st->z[ch];

        if (!z->sensor_ok) {
            z->ptc_on = false;
            z->target_c = 0.0f;
            z->ttl_remaining_s = 0u;
            z->fault = st->ntc_armed ? FAULT_SENSOR : FAULT_NONE;
            pid_reset(&s_pid[ch]);
            continue;
        }

        if (z->ntc_overtemp || z->temp_c >= s_hard_cutoff_c) {
            z->ptc_on = false;
            z->target_c = 0.0f;
            z->ttl_remaining_s = 0u;
            z->fault = FAULT_OVERTEMP;
            pid_reset(&s_pid[ch]);
            continue;
        }

        if (z->target_c <= 1.0f || z->ttl_remaining_s == 0u) {
            z->ptc_on = false;
            pid_reset(&s_pid[ch]);
            continue;
        }

        /* 2000ms softwarove PWM okno: pwm 0..800 -> 0..1600 ms ON */
        uint32_t on_ms = (uint32_t)s_pid[ch].pwm * 2u;
        z->ptc_on = (on_ms > 0u && win_pos < on_ms);
    }

    zone_apply_outputs(st);
}
