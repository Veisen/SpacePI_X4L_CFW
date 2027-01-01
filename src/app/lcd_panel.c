#include "lcd_panel.h"
#include "dryer_config.h"
#include <string.h>

#define LCD_FRAME_LEN     20u
#define LCD_INIT_COUNT    16u
#define LCD_SYNC_BYTE     0x7Eu
#define LCD_DRIVER_INIT_DELAY_MS 5u

/* 7segmentová tabulka číslic 0..9 z 0x080069C4..0x080069CD */
static const uint8_t LCD_DIGITS[10] = {
    0xFAu, /* 0 */
    0x60u, /* 1 */
    0xD6u, /* 2 */
    0xF4u, /* 3 */
    0x6Cu, /* 4 */
    0xBCu, /* 5 */
    0xBEu, /* 6 */
    0xE0u, /* 7 */
    0xFEu, /* 8 */
    0xFCu  /* 9 */
};

/* 9 originálních názvů filamentů pro frame[14..19] z 0x080069CE..0x08006A0C */
static const uint8_t LCD_FILAMENTS[9][6] = {
    { 0x04, 0x04, 0x04, 0xCE, 0x1A, 0xEE }, /* 0: ---PLA */
    { 0x04, 0x04, 0x04, 0xEE, 0xFE, 0xBC }, /* 1: ---ABS */
    { 0x04, 0x04, 0xCE, 0x9E, 0x8A, 0xBA }, /* 2: --PETG */
    { 0x04, 0x04, 0x04, 0xCE, 0x9E, 0x8A }, /* 3: ---PET */
    { 0x04, 0x04, 0x04, 0x04, 0xCE, 0x9A }, /* 4: ----PC */
    { 0x04, 0x04, 0x04, 0xEE, 0xBC, 0xEE }, /* 5: ---ASA */
    { 0x04, 0x04, 0x04, 0x04, 0xCE, 0xEE }, /* 6: ----PA */
    { 0x04, 0xCE, 0xEE, 0x04, 0x9A, 0x8E }, /* 7: -PA-CF */
    { 0x04, 0x04, 0x04, 0x8A, 0xCE, 0x7A }  /* 8: ---TPU */
};

static const uint8_t LCD_RH_OFF_LABEL[6] = {
    0x06u, 0x6Eu, 0x04u, 0xFAu, 0x8Eu, 0x8Eu /* rH-OFF */
};
static const uint8_t LCD_RH_ON_LABEL[6] = {
    0x06u, 0x6Eu, 0x04u, 0xFAu, 0x26u, 0x00u /* rH-On  */
};
static const uint8_t LCD_CONT_OFF_LABEL[6] = {
    0x9Au, 0x26u, 0x04u, 0xFAu, 0x8Eu, 0x8Eu /* Cn-OFF */
};
static const uint8_t LCD_CONT_ON_LABEL[6] = {
    0x9Au, 0x26u, 0x04u, 0xFAu, 0x26u, 0x00u /* Cn-On  */
};
static uint8_t lcd_pick_filament(float target_c) {
    if (target_c <= 52.0f) return 0u; /* PLA  (50 °C) */
    if (target_c <= 60.0f) return 8u; /* TPU  (60 °C) */
    if (target_c <= 65.0f) return 2u; /* PETG (65 °C) */
    if (target_c <= 70.0f) return 4u; /* PC   (70 °C) */
    return 1u;                        /* ABS  (>70 °C) */
}

/* 16 boot rámců z 0x08006A60..0x08006B9F */
static const uint8_t LCD_BOOT_FRAMES[LCD_INIT_COUNT][LCD_FRAME_LEN] = {
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x01,0x00,0x00,0x00,0x00},
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x10,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x01,0x00,0x00,0x00,0x00},
    {0x00,0x00,0x00,0x00,0x00,0x10,0x00,0x10,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x01,0x00,0x00,0x00,0x00},
    {0x00,0x00,0x00,0x10,0x00,0x10,0x00,0x10,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x01,0x00,0x00,0x00,0x00},
    {0x00,0x00,0x00,0x10,0x00,0x10,0x00,0x10,0x00,0x00,0x00,0x00,0x00,0x00,0xFF,0xFF,0xFE,0xFE,0xFE,0xFF},
    {0x00,0x00,0xF0,0xFF,0xFF,0xFF,0xFF,0xFF,0x0F,0x00,0x00,0x00,0x00,0x00,0xFF,0xFF,0xFE,0xFE,0xFE,0xFF},
    {0xFF,0xFF,0xF7,0xFF,0xFF,0xFF,0xFF,0xFF,0x0F,0x00,0x00,0x00,0x00,0x00,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF},
    {0xFF,0xFF,0xF7,0xFF,0xFF,0xFF,0xFF,0xFF,0x0F,0x00,0x00,0x00,0x00,0x00,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF},
    {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0x0F,0xFF,0xFF,0xFF,0xFF,0x4F,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF},
    {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0x1F,0xFF,0xFF,0xFF,0xFF,0x4F,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF},
    {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0x3F,0xFF,0xFF,0xFF,0xFF,0x4F,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF},
    {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0x7F,0xFF,0xFF,0xFF,0xFF,0x4F,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF},
    {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0x4F,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF},
    {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xCF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF},
    {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xEF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF},
    {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF},
};

static inline void lcd_gpio_set(uint32_t mask)      { GPIO_BOP(GPIOB) = mask; }
static inline void lcd_gpio_clr(uint32_t mask)      { GPIO_BC(GPIOB)  = mask; }
static inline uint32_t lcd_gpio_read(uint32_t mask) { return (GPIO_ISTAT(GPIOB) & mask) ? 1u : 0u; }

static void lcd_delay_loops(volatile uint32_t n) {
    while (n-- > 0u) {
        __asm__ volatile ("nop");
    }
}

/* I2C START dle FUN_080043c0 */
static void lcd_bus_open(void) {
    lcd_gpio_set(PIN_LCD_SDA_MASK);
    lcd_gpio_set(PIN_LCD_SCL_MASK);
    lcd_delay_loops(0xF0u);
    lcd_gpio_clr(PIN_LCD_SDA_MASK);
    lcd_delay_loops(0xF0u);
    lcd_gpio_clr(PIN_LCD_SCL_MASK);
}

/* I2C STOP dle FUN_08004418 */
static void lcd_bus_close(void) {
    lcd_gpio_clr(PIN_LCD_SDA_MASK);
    lcd_gpio_set(PIN_LCD_SCL_MASK);
    lcd_delay_loops(0xF0u);
    lcd_gpio_set(PIN_LCD_SDA_MASK);
    lcd_delay_loops(0xF0u);
}

/* MSB-first byte dle FUN_08004344 */
static void lcd_tx_byte(uint8_t val) {
    for (uint8_t bit = 0; bit < 8u; bit++) {
        if ((val & 0x80u) != 0u) lcd_gpio_set(PIN_LCD_SDA_MASK);
        else                     lcd_gpio_clr(PIN_LCD_SDA_MASK);
        val <<= 1;
        lcd_delay_loops(0x78u);
        lcd_gpio_set(PIN_LCD_SCL_MASK);
        lcd_delay_loops(0xF0u);
        lcd_gpio_clr(PIN_LCD_SCL_MASK);
        lcd_delay_loops(0x78u);
    }
}

/* ACK check dle FUN_080042a4 (1 = NACK/abort) */
static uint32_t lcd_wait_ack(void) {
    lcd_gpio_set(PIN_LCD_SDA_MASK);
    lcd_delay_loops(0x78u);
    lcd_gpio_set(PIN_LCD_SCL_MASK);
    uint32_t ack = lcd_gpio_read(PIN_LCD_SDA_MASK);
    lcd_delay_loops(0xF0u);
    lcd_gpio_clr(PIN_LCD_SCL_MASK);
    lcd_delay_loops(0x78u);
    return ack;
}

static void lcd_hw_send_frame(const uint8_t *frame, uint8_t len) {
    if (len > LCD_FRAME_LEN) len = LCD_FRAME_LEN;

    lcd_bus_open();
    lcd_tx_byte(LCD_SYNC_BYTE);
    if (lcd_wait_ack() == 1u) {
        lcd_bus_close();
        return;
    }

    lcd_tx_byte(0x00u);
    if (lcd_wait_ack() == 1u) {
        lcd_bus_close();
        return;
    }

    for (uint8_t i = 0; i < len; i++) {
        lcd_tx_byte(frame[i]);
        if (lcd_wait_ack() == 1u) {
            break;
        }
    }
    lcd_bus_close();
}

static void lcd_hw_send_command(uint8_t command) {
    lcd_bus_open();
    lcd_tx_byte(LCD_SYNC_BYTE);
    if (lcd_wait_ack() == 0u) {
        lcd_tx_byte(command);
        (void)lcd_wait_ack();
    }
    lcd_bus_close();
}

static uint32_t clamp_u32(float v, uint32_t lo, uint32_t hi) {
    if (v <= (float)lo) return lo;
    if (v >= (float)hi) return hi;
    return (uint32_t)(v + 0.5f);
}

/* Složení času HH:MM:SS do bajtů [2..8] dle FUN_080039f8 */
static void lcd_encode_time(uint8_t *buf, uint32_t total_s) {
    uint32_t h = (total_s / 3600u) % 100u;
    uint32_t m = (total_s / 60u) % 60u;
    uint32_t s = total_s % 60u;

    uint8_t d[6];
    d[0] = LCD_DIGITS[h / 10u];
    d[1] = LCD_DIGITS[h % 10u];
    d[2] = LCD_DIGITS[m / 10u];
    d[3] = LCD_DIGITS[m % 10u];
    d[4] = LCD_DIGITS[s / 10u];
    d[5] = LCD_DIGITS[s % 10u];

    buf[2] = (uint8_t)(d[0] << 4);
    buf[3] = (uint8_t)((d[0] >> 4) | (d[1] << 4));
    buf[4] = (uint8_t)((d[1] >> 4) | (d[2] << 4) | 0x10u); /* dvojtečka */
    buf[5] = (uint8_t)((d[2] >> 4) | (d[3] << 4));
    buf[6] = (uint8_t)((d[3] >> 4) | (d[4] << 4) | 0x10u); /* dvojtečka */
    buf[7] = (uint8_t)((d[4] >> 4) | (d[5] << 4));
    buf[8] = (uint8_t)(d[5] >> 4);
}

static uint8_t  s_boot_idx    = 0;
static bool     s_boot_done   = false;
static bool     s_driver_ready = false;
static uint32_t s_last_ms     = 0;
static uint8_t  s_disp_zone   = 0;
static uint8_t  s_anim_step   = 0;
static uint32_t s_anim_ms     = 0;
static bool     s_blink_off   = false;
static uint32_t s_blink_ms    = 0;
static uint8_t  s_frame_buf[LCD_FRAME_LEN];
static bool     s_unit_f      = false;
static lcd_language_t s_language = LCD_LANG_CS;

void lcd_panel_set_fahrenheit(bool en) {
    s_unit_f  = en;
    s_last_ms = 0; /* vynutí okamžité překreslení */
}

bool lcd_panel_is_fahrenheit(void) {
    return s_unit_f;
}

void lcd_panel_set_language(lcd_language_t language) {
    if (language > LCD_LANG_ES) return;
    s_language = language;
    s_last_ms = 0;
}

lcd_language_t lcd_panel_get_language(void) {
    return s_language;
}

void lcd_panel_init_start(uint32_t now_ms) {
    s_boot_idx  = 0;
    s_boot_done = false;
    s_driver_ready = false;
    s_last_ms   = now_ms;
    s_disp_zone = 0;
    s_anim_step = 0;
    s_anim_ms   = now_ms;
    s_blink_off = false;
    s_blink_ms  = now_ms;
    memset(s_frame_buf, 0, sizeof(s_frame_buf));
}

void lcd_panel_select_zone(uint8_t zone, uint32_t now_ms) {
    s_disp_zone = (zone & 1u);
    s_last_ms   = now_ms - LCD_REFRESH_MS; /* vynutí okamžité překreslení */
}

static lcd_edit_mode_t s_edit_mode[2]   = { LCD_EDIT_NONE, LCD_EDIT_NONE };
static float           s_preview_t[2]   = { 50.0f, 50.0f };
static uint32_t        s_preview_dur[2] = { 4u * 3600u, 4u * 3600u };
static bool            s_preview_rh_finish[2] = { false, false };
static float           s_preview_rh_target[2] = { RH_FINISH_DEFAULT_PCT, RH_FINISH_DEFAULT_PCT };
static bool            s_preview_continuous[2] = { false, false };
static char            s_preview_label[2][PRESET_LABEL_MAX + 1u] = { "PLA", "PLA" };

void lcd_panel_set_edit(uint8_t ch, lcd_edit_mode_t mode, float preview_temp_c,
                        uint32_t preview_dur_s, bool rh_finish_enabled,
                        float rh_target_pct, bool continuous,
                        const char *preview_label) {
    if (ch >= 2u) return;
    s_edit_mode[ch]   = mode;
    s_preview_t[ch]   = preview_temp_c;
    s_preview_dur[ch] = preview_dur_s;
    s_preview_rh_finish[ch] = rh_finish_enabled;
    s_preview_rh_target[ch] = rh_target_pct;
    s_preview_continuous[ch] = continuous;
    memset(s_preview_label[ch], 0, sizeof(s_preview_label[ch]));
    if (preview_label != NULL) {
        size_t i = 0u;
        while (i < PRESET_LABEL_MAX && preview_label[i] != '\0') {
            s_preview_label[ch][i] = preview_label[i];
            i++;
        }
    }
    if (mode != LCD_EDIT_NONE) {
        s_disp_zone = ch; /* při editaci hned přepni na upravovanou komoru */
        s_blink_off = false; /* při změně položky hned zobraz novou hodnotu */
        s_blink_ms  = 0u;
    }
}

static uint8_t lcd_encode_label_char(char c) {
    if (c >= '0' && c <= '9') return LCD_DIGITS[c - '0'];
    switch (c) {
        case 'A': return 0xEEu;
        case 'B': return 0x3Eu; /* b */
        case 'C': return 0x9Au;
        case 'D': return 0x76u; /* d */
        case 'E': return 0x9Eu;
        case 'F': return 0x8Eu;
        case 'G': return 0xBAu;
        case 'H': return 0x6Eu; /* H */
        case 'I': return 0x60u;
        case 'J': return 0x70u; /* J */
        case 'L': return 0x1Au;
        case 'N': return 0x26u; /* n */
        case 'O': return 0xFAu;
        case 'P': return 0xCEu;
        case 'Q': return 0xECu;
        case 'R': return 0x06u; /* r */
        case 'S': return 0xBCu;
        case 'T': return 0x1Eu; /* t */
        case 'U':
        case 'V': return 0x7Au;
        case 'Y': return 0x7Cu; /* y */
        case 'Z': return 0xD6u;
        default: return 0x04u;
    }
}

static void lcd_encode_text(uint8_t *frame, const char *text) {
    uint8_t i = 0u;
    for (; i < PRESET_LABEL_MAX && text[i] != '\0'; i++) {
        frame[14u + i] = text[i] == ' ' ? 0u : lcd_encode_label_char(text[i]);
    }
    for (; i < PRESET_LABEL_MAX; i++) frame[14u + i] = 0u;
}

static const char *lcd_lang_code_label(void) {
    switch (s_language) {
        case LCD_LANG_CS: return "LG CS";
        case LCD_LANG_EN: return "LG EN";
        case LCD_LANG_DE: return "LG DE";
        case LCD_LANG_PL: return "LG PL";
        case LCD_LANG_SK: return "LG SLO";
        case LCD_LANG_RU: return "LG RU";
        case LCD_LANG_FR: return "LG FR";
        case LCD_LANG_ES: return "LG ES";
        default:          return "LG CS";
    }
}

static const char *lcd_sensor_label(void) {
    switch (s_language) {
        case LCD_LANG_CS: return "CIDLO";
        case LCD_LANG_RU: return "DATCHI";
        case LCD_LANG_FR: return "CAPTEU";
        default:          return "SENSOR";
    }
}

static const char *lcd_preheat_label(void) {
    switch (s_language) {
        case LCD_LANG_CS:
        case LCD_LANG_SK: return "OHREV";
        case LCD_LANG_DE: return "HEIZ";
        case LCD_LANG_PL: return "GRZEJ";
        case LCD_LANG_RU: return "NAGREV";
        case LCD_LANG_FR: return "CHAUF";
        case LCD_LANG_ES: return "CALOR";
        default:          return "HEATUP";
    }
}

static const char *lcd_manual_label(void) {
    switch (s_language) {
        case LCD_LANG_CS: return "RUCNI";
        case LCD_LANG_SK: return "RUCNY";
        case LCD_LANG_DE: return "HAND";
        case LCD_LANG_PL: return "RECZNY";
        case LCD_LANG_RU: return "RUCNOI";
        case LCD_LANG_FR: return "PERSO";
        case LCD_LANG_ES:
        default:          return "USER";
    }
}

static const char *lcd_print_label(void) {
    switch (s_language) {
        case LCD_LANG_SK: return "TLAC";
        case LCD_LANG_RU: return "PECAT";
        default:          return "PRINT";
    }
}

static const char *lcd_hold_label(void) {
    switch (s_language) {
        case LCD_LANG_EN: return "HOLD";
        case LCD_LANG_DE:
        case LCD_LANG_FR: return "PAUSE";
        case LCD_LANG_ES: return "PAUSA";
        default:          return "PAUZA";
    }
}

static const char *lcd_rh_set_label(void) {
    switch (s_language) {
        case LCD_LANG_CS:
        case LCD_LANG_SK: return "RH CIL";
        case LCD_LANG_DE: return "RHSOLL";
        case LCD_LANG_PL:
        case LCD_LANG_RU: return "RH CEL";
        case LCD_LANG_FR: return "RH BUT";
        case LCD_LANG_ES: return "RH FIN";
        default:          return "RH SET";
    }
}

void lcd_panel_tick(const dryer_state_t *st, uint32_t now_ms) {
    if (!s_driver_ready) {
        if ((now_ms - s_last_ms) < LCD_DRIVER_INIT_DELAY_MS) {
            return;
        }
        lcd_hw_send_command(0x9Cu);
        lcd_hw_send_command(0xC0u);
        lcd_hw_send_command(0x72u);
        s_driver_ready = true;
        s_last_ms = now_ms;
        return;
    }

    if (!s_boot_done) {
        if (s_boot_idx == 0 || (now_ms - s_last_ms) >= LCD_BOOT_DELAY_MS) {
            lcd_hw_send_frame(LCD_BOOT_FRAMES[s_boot_idx], LCD_FRAME_LEN);
            s_last_ms = now_ms;
            s_boot_idx++;
            if (s_boot_idx >= LCD_INIT_COUNT) {
                s_boot_done = true;
            }
        }
        return;
    }

    if ((now_ms - s_last_ms) < LCD_REFRESH_MS) {
        return;
    }
    s_last_ms = now_ms;

    const zone_state_t *z  = &st->z[s_disp_zone];
    const dry_cycle_state_t *cycle = &st->cycle[s_disp_zone];
    lcd_edit_mode_t     em = s_edit_mode[s_disp_zone];
    bool cycle_active = (cycle->phase != DRY_CYCLE_IDLE);
    bool running   = (z->target_c > 1.0f && (z->ttl_remaining_s > 0u || cycle_active));
    if (em != LCD_EDIT_NONE) {
        if (s_blink_ms == 0u) {
            s_blink_ms = now_ms;
            s_blink_off = false;
        } else if ((now_ms - s_blink_ms) >= LCD_REFRESH_MS) {
            s_blink_ms = now_ms;
            s_blink_off = !s_blink_off;
        }
    } else {
        s_blink_off = false;
        s_blink_ms = 0u;
    }
    bool blink_off = (em != LCD_EDIT_NONE) && s_blink_off;

    float disp_t_f = (em == LCD_EDIT_TEMP || em == LCD_EDIT_PRESET) ? s_preview_t[s_disp_zone] : z->temp_c;
    if (s_unit_f) {
        disp_t_f = disp_t_f * 1.8f + 32.0f;
    }
    uint32_t temp     = clamp_u32(disp_t_f, 0u, 199u);
    float rh_value = z->rh_pct;
    if (em == LCD_EDIT_RH_TARGET) {
        rh_value = s_preview_rh_target[s_disp_zone];
    } else if (cycle_active && cycle->phase == DRY_CYCLE_RH_FINISH) {
        rh_value = z->rh_pct;
    }
    uint32_t rh = clamp_u32(rh_value, 0u, 99u);

    uint32_t disp_sec = s_preview_dur[s_disp_zone];
    if (em == LCD_EDIT_CONTINUOUS && s_preview_continuous[s_disp_zone]) {
        disp_sec = 0u;
    } else if (em != LCD_EDIT_TIME && running) {
        if (cycle->continuous) {
            disp_sec = 0u;
        } else if (cycle->phase == DRY_CYCLE_RH_FINISH) {
            disp_sec = cycle->rh_extension_remaining_s;
        } else if (cycle_active) {
            disp_sec = cycle->remaining_s;
        } else {
            disp_sec = z->ttl_remaining_s;
        }
    }

    memset(s_frame_buf, 0, sizeof(s_frame_buf));

    /* Čas HH:MM:SS do bajtů [2..8] (při editaci času bliká) */
    if (!(em == LCD_EDIT_TIME && blink_off)) {
        lcd_encode_time(s_frame_buf, disp_sec);
    }

    /* Humidity digits also carry the droplet and RH symbols in bit 0. */
    if (!z->aht_valid) {
        s_frame_buf[9] = 0x04u;
        s_frame_buf[10] = 0x04u;
    } else if (!(em == LCD_EDIT_RH_TARGET && blink_off) &&
               !(cycle_active && cycle->phase == DRY_CYCLE_RH_FINISH && ((now_ms / 700u) & 1u))) {
        s_frame_buf[9]  = (uint8_t)(LCD_DIGITS[(rh / 10u) % 10u] | 0x01u);
        s_frame_buf[10] = (uint8_t)(LCD_DIGITS[rh % 10u] | 0x01u);
    }

    /* Teplota do bajtů [11..12] (při editaci teploty blikají číslice, ikona °C/°F svítí) */
    if (!z->aht_valid) {
        s_frame_buf[11] = 0x04u;
        s_frame_buf[12] = 0x04u;
    } else if (em == LCD_EDIT_TEMP && blink_off) {
        s_frame_buf[11] = 0x00u;
        s_frame_buf[12] = s_unit_f ? 0x00u : 0x01u;
    } else {
        s_frame_buf[11] = (uint8_t)(LCD_DIGITS[(temp / 10u) % 10u] | (temp >= 100u ? 0x01u : 0x00u));
        s_frame_buf[12] = (uint8_t)(LCD_DIGITS[temp % 10u] | 0x01u); /* humidity percent symbol */
    }
    s_frame_buf[LCD_UNIT_BYTE] |= s_unit_f ? LCD_UNIT_F_MASK : LCD_UNIT_C_MASK;

    /* Indikátor vybrané komory L / R */
    if (s_disp_zone == 0u) {
        s_frame_buf[2] |= 0x08u;   /* L */
    } else {
        s_frame_buf[13] |= 0x40u;  /* R */
    }

    /* 7dílná animace topení (frame[8] bity 4..7 + frame[13] bity 7, 5, 4) */
    if (z->ptc_active) {
        if ((now_ms - s_anim_ms) >= LCD_REFRESH_MS) {
            s_anim_ms = now_ms;
            s_anim_step = (uint8_t)((s_anim_step + 1u) % 8u);
        }
        uint8_t bar = (uint8_t)((1u << s_anim_step) - 1u); /* 0..0x7F */
        s_frame_buf[8]  |= (uint8_t)((bar & 0x0Fu) << 4);
        s_frame_buf[13] |= (uint8_t)(((bar >> 4) & 1u) << 7);
        s_frame_buf[13] |= (uint8_t)(((bar >> 5) & 1u) << 5);
        s_frame_buf[13] |= (uint8_t)(((bar >> 6) & 1u) << 4);
    } else {
        s_anim_step = 0u;
        s_anim_ms = now_ms;
    }

    /* Název filamentu do bajtů [14..19] (při editaci presetu bliká na prázdno) */
    if (!z->aht_valid || z->fault == FAULT_SENSOR) {
        lcd_encode_text(s_frame_buf, lcd_sensor_label());
    } else if (em == LCD_EDIT_PRESET) {
        if (blink_off) {
            memset(&s_frame_buf[14], 0x00u, 6u);
        } else {
            lcd_encode_text(s_frame_buf, s_preview_label[s_disp_zone]);
        }
    } else if (em == LCD_EDIT_RH_FINISH) {
        const uint8_t *label = s_preview_rh_finish[s_disp_zone]
                               ? LCD_RH_ON_LABEL : LCD_RH_OFF_LABEL;
        memcpy(&s_frame_buf[14], label, 6u);
    } else if (em == LCD_EDIT_RH_TARGET) {
        lcd_encode_text(s_frame_buf, lcd_rh_set_label());
    } else if (em == LCD_EDIT_CONTINUOUS) {
        const uint8_t *label = s_preview_continuous[s_disp_zone]
                               ? LCD_CONT_ON_LABEL : LCD_CONT_OFF_LABEL;
        memcpy(&s_frame_buf[14], label, 6u);
    } else if (em == LCD_EDIT_UNIT) {
        lcd_encode_text(s_frame_buf, s_unit_f ? "UNIT F" : "UNIT C");
    } else if (em == LCD_EDIT_LANG) {
        lcd_encode_text(s_frame_buf, lcd_lang_code_label());
    } else if (cycle_active && cycle->phase == DRY_CYCLE_HOLD) {
        lcd_encode_text(s_frame_buf, lcd_hold_label());
    } else if (cycle_active && cycle->source == DRY_SOURCE_PRINT) {
        lcd_encode_text(s_frame_buf, lcd_print_label());
    } else if (cycle_active && cycle->source == DRY_SOURCE_MANUAL) {
        lcd_encode_text(s_frame_buf, lcd_manual_label());
    } else if (cycle_active && cycle->phase == DRY_CYCLE_PREHEAT) {
        lcd_encode_text(s_frame_buf, lcd_preheat_label());
    } else if (running || em != LCD_EDIT_NONE) {
        float fil_t = running ? z->target_c : s_preview_t[s_disp_zone];
        uint8_t fidx = lcd_pick_filament(fil_t);
        memcpy(&s_frame_buf[14], LCD_FILAMENTS[fidx], 6u);
    } else {
        memset(&s_frame_buf[14], 0x04u, 6u);
    }

    /* Fixed key and status symbols from the X4L display map. */
    s_frame_buf[2]  |= 0x10u; /* TIME */
    s_frame_buf[3]  |= 0x10u; /* gear */
    s_frame_buf[5]  |= 0x10u; /* arrow up */
    s_frame_buf[7]  |= 0x10u; /* arrow down */
    s_frame_buf[13] |= 0x08u; /* PV */
    s_frame_buf[15] |= 0x01u; /* L/R key */
    s_frame_buf[19] |= 0x01u; /* material */
    s_frame_buf[running ? 16u : 18u] |= 0x01u; /* ON / OFF */

    lcd_hw_send_frame(s_frame_buf, LCD_FRAME_LEN);
}