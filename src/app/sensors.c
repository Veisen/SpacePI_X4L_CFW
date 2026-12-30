#include "sensors.h"
#include "dryer_config.h"
#include <math.h>

#define NTC_LUT_LEN 166u /* 0xA6: -15 °C (idx 0) .. +150 °C (idx 165), 100k NTC */

static const uint32_t NTC_LUT_OHM[NTC_LUT_LEN] = {
    732189u, 692124u, 654500u, 619154u, 585935u, 554702u, 525325u, 497682u,
    471662u, 447160u, 424078u, 402326u, 381820u, 362482u, 344238u, 327020u,
    310764u, 295412u, 280908u, 267201u, 254243u, 241988u, 230394u, 219422u,
    209036u, 199201u, 189884u, 181056u, 172688u, 164754u, 157229u, 150090u,
    143314u, 136883u, 130775u, 124973u, 119461u, 114222u, 109242u, 104505u,
    100000u,  95713u,  91633u,  87749u,  84051u,  80527u,  77171u,  73972u,
     70922u,  68014u,  65241u,  62595u,  60071u,  57661u,  55360u,  53164u,
     51065u,  49060u,  47144u,  45313u,  43562u,  41888u,  40286u,  38754u,
     37288u,  35884u,  34541u,  33254u,  32021u,  30841u,  29710u,  28625u,
     27586u,  26590u,  25634u,  24717u,  23838u,  22994u,  22184u,  21406u,
     20659u,  19942u,  19254u,  18592u,  17956u,  17345u,  16758u,  16193u,
     15650u,  15128u,  14625u,  14142u,  13676u,  13229u,  12798u,  12383u,
     11983u,  11598u,  11227u,  10870u,  10525u,  10194u,   9874u,   9565u,
      9268u,   8981u,   8704u,   8437u,   8180u,   7931u,   7691u,   7460u,
      7236u,   7020u,   6812u,   6610u,   6416u,   6227u,   6046u,   5870u,
      5700u,   5536u,   5378u,   5224u,   5076u,   4932u,   4793u,   4659u,
      4529u,   4403u,   4281u,   4163u,   4048u,   3938u,   3831u,   3727u,
      3626u,   3529u,   3435u,   3343u,   3254u,   3168u,   3085u,   3004u,
      2926u,   2850u,   2776u,   2705u,   2635u,   2568u,   2503u,   2439u,
      2378u,   2318u,   2260u,   2203u,   2149u,   2096u,   2044u,   1994u,
      1945u,   1898u,   1852u,   1807u,   1764u,   1722u,
};

static volatile uint32_t s_adc_dma_buf[NTC_SAMPLES_PER_CH * 2u];

volatile uint32_t *sensors_get_adc_dma_buf(void) {
    return s_adc_dma_buf;
}

uint32_t sensors_get_adc_dma_count(void) {
    return NTC_SAMPLES_PER_CH * 2u;
}

/* Přesný přepočet dle FUN_08002608: vrací 0.1 °C (např. 250 = 25.0 °C) nebo NTC_FAULT_RAW */
int16_t ntc_ohm_to_decic(uint32_t r_ohm) {
    uint32_t idx = 0u;

    while (idx < NTC_LUT_LEN && r_ohm < NTC_LUT_OHM[idx]) {
        idx++;
    }

    if (idx == 0u || idx == NTC_LUT_LEN) {
        return NTC_FAULT_RAW;
    }

    uint32_t r_prev = NTC_LUT_OHM[idx - 1u];
    uint32_t denom = r_prev - NTC_LUT_OHM[idx];
    if (denom == 0u) {
        return NTC_FAULT_RAW;
    }

    int32_t frac = (int32_t)(((r_prev - r_ohm) * 10u) / denom);
    return (int16_t)(frac + (int32_t)(idx * 10u) - 160);
}

/* Hooky pro 2x AHT20 na PB12-PB15 (adresa 0x38) z hw_bsp.c */
__attribute__((weak)) bool hw_read_aht20(float *temp_c, float *rh_pct) {
    (void)temp_c;
    (void)rh_pct;
    return false;
}

extern bool hw_aht20_get_ch(uint8_t ch, float *temp_c, float *rh_pct);

static uint32_t ntc_median_adc(uint8_t ch) {
    uint32_t s[NTC_SAMPLES_PER_CH];

    for (uint8_t i = 0; i < NTC_SAMPLES_PER_CH; i++) {
        s[i] = s_adc_dma_buf[i * 2u + ch] & 0x0FFFu;
    }

    for (uint8_t i = 0; i < NTC_SAMPLES_PER_CH - 1u; i++) {
        for (uint8_t j = 0; j < NTC_SAMPLES_PER_CH - 1u - i; j++) {
            if (s[j + 1u] < s[j]) {
                uint32_t t = s[j];
                s[j] = s[j + 1u];
                s[j + 1u] = t;
            }
        }
    }
    return s[NTC_SAMPLES_PER_CH / 2u];
}

static uint32_t ntc_adc_to_ohm(uint32_t adc_med) {
    if (adc_med >= ADC_FULL_SCALE) {
        return 0xFFFFFFFFu;
    }
    return (adc_med * NTC_PULLUP_OHM) / (ADC_FULL_SCALE - adc_med);
}

void sensors_poll(dryer_state_t *st) {
    float dummy_t = 0.0f, dummy_rh = 0.0f;
    (void)hw_read_aht20(&dummy_t, &dummy_rh); /* posune stavový automat obou AHT20 */

    for (uint8_t ch = 0; ch < 2u; ch++) {
        zone_state_t *z = &st->z[ch];
        int16_t d = ntc_ohm_to_decic(ntc_adc_to_ohm(ntc_median_adc(ch)));

        z->ntc_decic    = d;
        z->ntc_fault    = st->ntc_armed && (d == NTC_FAULT_RAW);
        z->ntc_overtemp = st->ntc_armed && (d != NTC_FAULT_RAW) && (d > NTC_OVERTEMP_DECIC);
        z->sensor_ok    = (d != NTC_FAULT_RAW);

        float aht_t = 0.0f, aht_rh = 0.0f;
        z->aht_valid = hw_aht20_get_ch(ch, &aht_t, &aht_rh) &&
                       isfinite(aht_t) && isfinite(aht_rh);
        if (z->aht_valid) {
            z->raw_temp_c = aht_t;
            z->temp_c = aht_t + st->sensor_temp_offset_c[ch];
            float corrected_rh = aht_rh + st->sensor_rh_offset_pct[ch];
            if (corrected_rh < 0.0f) corrected_rh = 0.0f;
            if (corrected_rh > 100.0f) corrected_rh = 100.0f;
            z->rh_pct = corrected_rh;
            z->rh_valid = true;
        } else if (z->sensor_ok) {
            z->raw_temp_c = (float)d * 0.1f;
            z->temp_c = z->raw_temp_c;
            z->rh_valid = false;
        } else {
            z->rh_valid = false;
        }
    }
}