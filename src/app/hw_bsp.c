#include "dryer_config.h"
#include "sensors.h"
#include <stdint.h>
#include <stdbool.h>

static volatile uint32_t s_ms = 0u;

/* RX ring buffer pro USART0 (aby bit-bang LCD/AHT20 neztrácel znaky při 115200 Bd) */
#define UART_RX_BUF_SZ 512u
static volatile uint8_t  s_rx_buf[UART_RX_BUF_SZ];
static volatile uint16_t s_rx_head = 0u;
static volatile uint16_t s_rx_tail = 0u;

void SysTick_Handler(void) {
    s_ms++;
}

uint32_t millis_now(void) {
    return s_ms;
}

void USART0_IRQHandler(void) {
    if (usart_interrupt_flag_get(USART0, USART_INT_FLAG_RBNE) != RESET) {
        uint8_t c = (uint8_t)usart_data_receive(USART0);
        uint16_t next = (uint16_t)((s_rx_head + 1u) % UART_RX_BUF_SZ);
        if (next != s_rx_tail) {
            s_rx_buf[s_rx_head] = c;
            s_rx_head = next;
        }
    }
    if (usart_flag_get(USART0, USART_FLAG_ORERR) != RESET) {
        (void)usart_data_receive(USART0); /* vyčistí overrun */
    }
}

void uart0_send_line(const char *s) {
    while (*s != '\0') {
        while (usart_flag_get(USART0, USART_FLAG_TBE) == RESET) {
        }
        usart_data_transmit(USART0, (uint8_t)*s++);
    }
}

int uart0_read_line(char *buf, int max_len) {
    static char acc[256];
    static int  idx = 0;

    while (s_rx_tail != s_rx_head) {
        char c = (char)s_rx_buf[s_rx_tail];
        s_rx_tail = (uint16_t)((s_rx_tail + 1u) % UART_RX_BUF_SZ);

        if (c == '\r') {
            continue;
        }
        if (c == '\n') {
            int copy_len = (idx < (max_len - 1)) ? idx : (max_len - 1);
            for (int i = 0; i < copy_len; i++) {
                buf[i] = acc[i];
            }
            buf[copy_len] = '\0';
            idx = 0;
            return copy_len;
        }
        if (idx < (int)(sizeof(acc) - 1u)) {
            acc[idx++] = c;
        } else {
            idx = 0; /* přetečení řádku -> zahodit */
        }
    }
    return 0;
}

static void hw_init_gpio(void) {
    rcu_periph_clock_enable(RCU_GPIOA);
    rcu_periph_clock_enable(RCU_GPIOB);
    rcu_periph_clock_enable(RCU_AF);

    /* PA6 enables the display supply/backlight on the original board. */
    gpio_bit_set(GPIOA, GPIO_PIN_6);
    gpio_init(GPIOA, GPIO_MODE_OUT_PP, GPIO_OSPEED_50MHZ, GPIO_PIN_6);

    /* Bezpečný výchozí stav před přepnutím na výstup: PTC i FAN striktně LOW */
    gpio_bit_reset(GPIOA, GPIO_PIN_9 | GPIO_PIN_10);
    gpio_init(GPIOA, GPIO_MODE_OUT_PP, GPIO_OSPEED_50MHZ, GPIO_PIN_9 | GPIO_PIN_10);

    gpio_bit_reset(GPIOB, GPIO_PIN_0 | GPIO_PIN_1);
    gpio_init(GPIOB, GPIO_MODE_OUT_PP, GPIO_OSPEED_50MHZ, GPIO_PIN_0 | GPIO_PIN_1);

    /* LCD soft-I2C: PB10 = SCL, PB11 = SDA (open-drain, klidový stav HIGH) */
    gpio_bit_set(GPIOB, GPIO_PIN_10 | GPIO_PIN_11);
    gpio_init(GPIOB, GPIO_MODE_OUT_OD, GPIO_OSPEED_50MHZ, GPIO_PIN_10 | GPIO_PIN_11);

    /* 2x AHT20 soft-I2C: PB12/PB13 (L_Box), PB14/PB15 (R_Box) (open-drain, HIGH) */
    gpio_bit_set(GPIOB, GPIO_PIN_12 | GPIO_PIN_13 | GPIO_PIN_14 | GPIO_PIN_15);
    gpio_init(GPIOB, GPIO_MODE_OUT_OD, GPIO_OSPEED_50MHZ,
              GPIO_PIN_12 | GPIO_PIN_13 | GPIO_PIN_14 | GPIO_PIN_15);

    /* NTC1/NTC2 analogové vstupy: PA0, PA1 */
    gpio_init(GPIOA, GPIO_MODE_AIN, GPIO_OSPEED_50MHZ, GPIO_PIN_0 | GPIO_PIN_1);

    /* Active-high keys need pull-downs so released inputs cannot float. */
    gpio_bit_reset(GPIOA, GPIO_PIN_2 | GPIO_PIN_3 | GPIO_PIN_4 | GPIO_PIN_5);
    gpio_init(GPIOA, GPIO_MODE_IPD, GPIO_OSPEED_50MHZ,
              GPIO_PIN_2 | GPIO_PIN_3 | GPIO_PIN_4 | GPIO_PIN_5);
}

static void hw_init_usart0(void) {
    rcu_periph_clock_enable(RCU_USART0);
    gpio_pin_remap_config(GPIO_USART0_REMAP, ENABLE);

    gpio_init(GPIOB, GPIO_MODE_AF_PP, GPIO_OSPEED_50MHZ, GPIO_PIN_6);       /* TX */
    gpio_init(GPIOB, GPIO_MODE_IN_FLOATING, GPIO_OSPEED_50MHZ, GPIO_PIN_7); /* RX */

    usart_deinit(USART0);
    usart_baudrate_set(USART0, UART_BAUDRATE);
    usart_receive_config(USART0, USART_RECEIVE_ENABLE);
    usart_transmit_config(USART0, USART_TRANSMIT_ENABLE);
    usart_interrupt_enable(USART0, USART_INT_RBNE);
    nvic_irq_enable(USART0_IRQn, 1u, 0u);
    usart_enable(USART0);
}

static void hw_init_adc_dma(void) {
    rcu_periph_clock_enable(RCU_DMA0);
    rcu_periph_clock_enable(RCU_ADC0);
    rcu_adc_clock_config(RCU_CKADC_CKAPB2_DIV8); /* 120 MHz / 8 = 15 MHz */

    dma_deinit(DMA0, DMA_CH0);
    dma_parameter_struct dma_cfg;
    dma_struct_para_init(&dma_cfg);
    dma_cfg.periph_addr  = (uint32_t)(&ADC_RDATA(ADC0));
    dma_cfg.periph_inc   = DMA_PERIPH_INCREASE_DISABLE;
    dma_cfg.memory_addr  = (uint32_t)sensors_get_adc_dma_buf();
    dma_cfg.memory_inc   = DMA_MEMORY_INCREASE_ENABLE;
    dma_cfg.periph_width = DMA_PERIPHERAL_WIDTH_32BIT;
    dma_cfg.memory_width = DMA_MEMORY_WIDTH_32BIT;
    dma_cfg.direction    = DMA_PERIPHERAL_TO_MEMORY;
    dma_cfg.number       = sensors_get_adc_dma_count();
    dma_cfg.priority     = DMA_PRIORITY_HIGH;
    dma_init(DMA0, DMA_CH0, &dma_cfg);
    dma_circulation_enable(DMA0, DMA_CH0);
    dma_channel_enable(DMA0, DMA_CH0);

    adc_deinit(ADC0);
    adc_mode_config(ADC_MODE_FREE);
    adc_special_function_config(ADC0, ADC_SCAN_MODE, ENABLE);
    adc_special_function_config(ADC0, ADC_CONTINUOUS_MODE, ENABLE);
    adc_data_alignment_config(ADC0, ADC_DATAALIGN_RIGHT);
    adc_channel_length_config(ADC0, ADC_REGULAR_CHANNEL, 2u);
    adc_regular_channel_config(ADC0, 0u, ADC_CHANNEL_0, ADC_SAMPLETIME_55POINT5);
    adc_regular_channel_config(ADC0, 1u, ADC_CHANNEL_1, ADC_SAMPLETIME_55POINT5);
    adc_external_trigger_source_config(ADC0, ADC_REGULAR_CHANNEL, ADC0_1_2_EXTTRIG_REGULAR_NONE);
    adc_external_trigger_config(ADC0, ADC_REGULAR_CHANNEL, ENABLE);
    adc_dma_mode_enable(ADC0);
    adc_enable(ADC0);

    /* ~2 ms ustálení před kalibrací */
    uint32_t t0 = millis_now();
    while ((millis_now() - t0) < 2u) {
    }

    adc_calibration_enable(ADC0);
    adc_software_trigger_enable(ADC0, ADC_REGULAR_CHANNEL);
}

void hw_init(void) {
    SystemCoreClockUpdate();
    SysTick_Config(SystemCoreClock / 1000u);

    hw_init_gpio();
    hw_init_usart0();
    hw_init_adc_dma();
}

/* ==================== AHT20 soft-I2C (PB12-PB15, adresa 0x38) ==================== */
#define AHT20_ADDR_W        0x70u       /* 0x38 << 1 */
#define AHT20_ADDR_R        0x71u

#define AHT20_CH0_SCL_MASK  (1u << 12)  /* PB12 (0x1000) - L_Box */
#define AHT20_CH0_SDA_MASK  (1u << 13)  /* PB13 (0x2000) - L_Box */
#define AHT20_CH1_SCL_MASK  (1u << 14)  /* PB14 (0x4000) - R_Box */
#define AHT20_CH1_SDA_MASK  (1u << 15)  /* PB15 (0x8000) - R_Box */

#define AHT20_MAX_FAILS     3u

typedef struct {
    uint32_t scl_mask;
    uint32_t sda_mask;
    bool inited;
    bool pending;
    bool valid;
    uint8_t fail_cnt;
    float temp_c;
    float rh_pct;
} aht20_ch_t;

static aht20_ch_t s_aht[2] = {
    { AHT20_CH0_SCL_MASK, AHT20_CH0_SDA_MASK, false, false, false, 0u, 0.0f, 0.0f },
    { AHT20_CH1_SCL_MASK, AHT20_CH1_SDA_MASK, false, false, false, 0u, 0.0f, 0.0f },
};

static void aht20_record_fail(aht20_ch_t *c) {
    if (c->fail_cnt < AHT20_MAX_FAILS) {
        c->fail_cnt++;
    }
    if (c->fail_cnt >= AHT20_MAX_FAILS) {
        c->valid = false;
    }
}

/* ~4-5 us při 120 MHz -> ~100 kHz I2C */
static void aht_delay_half(void) {
    for (volatile uint32_t i = 0; i < 160u; i++) {
        __asm__ volatile ("nop");
    }
}

static inline void aht_set(uint32_t mask) { GPIO_BOP(GPIOB) = mask; }
static inline void aht_clr(uint32_t mask) { GPIO_BC(GPIOB)  = mask; }
static inline uint32_t aht_rd(uint32_t mask) {
    return (GPIO_ISTAT(GPIOB) & mask) ? 1u : 0u;
}

static void aht_i2c_start(const aht20_ch_t *c) {
    aht_set(c->sda_mask);
    aht_set(c->scl_mask);
    aht_delay_half();
    aht_clr(c->sda_mask);
    aht_delay_half();
    aht_clr(c->scl_mask);
}

static void aht_i2c_stop(const aht20_ch_t *c) {
    aht_clr(c->sda_mask);
    aht_delay_half();
    aht_set(c->scl_mask);
    aht_delay_half();
    aht_set(c->sda_mask);
    aht_delay_half();
}

static bool aht_i2c_write(const aht20_ch_t *c, uint8_t b) {
    for (uint8_t i = 0; i < 8u; i++) {
        if (b & 0x80u) aht_set(c->sda_mask);
        else           aht_clr(c->sda_mask);
        b <<= 1;
        aht_delay_half();
        aht_set(c->scl_mask);
        aht_delay_half();
        aht_clr(c->scl_mask);
    }
    aht_set(c->sda_mask); /* uvolnit SDA pro ACK */
    aht_delay_half();
    aht_set(c->scl_mask);
    aht_delay_half();
    bool ack = (aht_rd(c->sda_mask) == 0u);
    aht_clr(c->scl_mask);
    return ack;
}

static uint8_t aht_i2c_read(const aht20_ch_t *c, bool send_ack) {
    uint8_t val = 0u;
    aht_set(c->sda_mask);
    for (uint8_t i = 0; i < 8u; i++) {
        val <<= 1;
        aht_delay_half();
        aht_set(c->scl_mask);
        aht_delay_half();
        if (aht_rd(c->sda_mask)) {
            val |= 1u;
        }
        aht_clr(c->scl_mask);
    }
    if (send_ack) aht_clr(c->sda_mask);
    else          aht_set(c->sda_mask);
    aht_delay_half();
    aht_set(c->scl_mask);
    aht_delay_half();
    aht_clr(c->scl_mask);
    aht_set(c->sda_mask);
    return val;
}

static uint8_t aht20_crc8(const uint8_t *buf, uint8_t len) {
    uint8_t crc = 0xFFu;
    for (uint8_t i = 0; i < len; i++) {
        crc ^= buf[i];
        for (uint8_t b = 0; b < 8u; b++) {
            crc = (crc & 0x80u) ? (uint8_t)((crc << 1) ^ 0x31u) : (uint8_t)(crc << 1);
        }
    }
    return crc;
}

static bool aht20_send_cmd3(const aht20_ch_t *c, uint8_t c0, uint8_t c1, uint8_t c2) {
    aht_i2c_start(c);
    bool ok = aht_i2c_write(c, AHT20_ADDR_W) &&
              aht_i2c_write(c, c0) &&
              aht_i2c_write(c, c1) &&
              aht_i2c_write(c, c2);
    aht_i2c_stop(c);
    return ok;
}

static void aht20_step_ch(aht20_ch_t *c) {
    if (!c->inited) {
        aht_i2c_start(c);
        if (!aht_i2c_write(c, AHT20_ADDR_R)) {
            aht_i2c_stop(c);
            c->valid = false;
            return;
        }
        uint8_t st = aht_i2c_read(c, false);
        aht_i2c_stop(c);

        if ((st & 0x08u) == 0u) {
            (void)aht20_send_cmd3(c, 0xBEu, 0x08u, 0x00u);
            c->valid = false;
            return;
        }
        c->inited = true;
    }

    if (c->pending) {
        uint8_t buf[7];
        aht_i2c_start(c);
        if (!aht_i2c_write(c, AHT20_ADDR_R)) {
            aht_i2c_stop(c);
            c->pending = false;
            aht20_record_fail(c);
            return;
        }
        for (uint8_t i = 0; i < 7u; i++) {
            buf[i] = aht_i2c_read(c, i < 6u);
        }
        aht_i2c_stop(c);

        bool status_ok = ((buf[0] & 0x98u) == 0x18u);
        if (status_ok && aht20_crc8(buf, 6u) == buf[6]) {
            uint32_t raw_rh = ((uint32_t)buf[1] << 12) | ((uint32_t)buf[2] << 4) | ((uint32_t)buf[3] >> 4);
            uint32_t raw_t  = (((uint32_t)buf[3] & 0x0Fu) << 16) | ((uint32_t)buf[4] << 8) | (uint32_t)buf[5];
            c->rh_pct = ((float)raw_rh * 100.0f) / 1048576.0f;
            c->temp_c = (((float)raw_t * 200.0f) / 1048576.0f) - 50.0f;
            c->fail_cnt = 0u;
            c->valid  = true;
        } else {
            aht20_record_fail(c);
        }
        c->pending = false;
    }

    if (aht20_send_cmd3(c, 0xACu, 0x33u, 0x00u)) {
        c->pending = true;
    } else {
        c->inited = false;
        aht20_record_fail(c);
    }
}

bool hw_read_aht20(float *temp_c, float *rh_pct) {
    aht20_step_ch(&s_aht[0]);
    aht20_step_ch(&s_aht[1]);

    if (!s_aht[0].valid && !s_aht[1].valid) {
        return false;
    }

    if (s_aht[0].valid && s_aht[1].valid) {
        *temp_c = (s_aht[0].temp_c >= s_aht[1].temp_c) ? s_aht[0].temp_c : s_aht[1].temp_c;
        *rh_pct = (s_aht[0].rh_pct >= s_aht[1].rh_pct) ? s_aht[0].rh_pct : s_aht[1].rh_pct;
    } else {
        const aht20_ch_t *ok = s_aht[0].valid ? &s_aht[0] : &s_aht[1];
        *temp_c = ok->temp_c;
        *rh_pct = ok->rh_pct;
    }
    return true;
}

bool hw_aht20_get_ch(uint8_t ch, float *temp_c, float *rh_pct) {
    if (ch >= 2u || !s_aht[ch].valid) {
        return false;
    }
    *temp_c = s_aht[ch].temp_c;
    *rh_pct = s_aht[ch].rh_pct;
    return true;
}

/* ==================== Tlačítka (PA2..PA5, aktivní HIGH) ==================== */
#define BTN_NONE        0u
#define BTN_LR_SHORT    1u   /* PA2 krátký stisk */
#define BTN_PLUS        2u   /* PA4 */
#define BTN_MINUS       4u   /* PA3 */
#define BTN_SET         8u   /* PA5 */
#define BTN_START_LONG  16u  /* PA5 dlouhý stisk >= 1500 ms */
#define BTN_LR_LONG     32u  /* PA2 dlouhý stisk >= 1500 ms */

uint8_t hw_buttons_poll(uint32_t now_ms) {
    static const uint32_t masks[4] = { GPIO_PIN_2, GPIO_PIN_4, GPIO_PIN_3, GPIO_PIN_5 };
    static const uint8_t  codes[4] = { BTN_LR_SHORT, BTN_PLUS, BTN_MINUS, BTN_SET };
    static bool     down[4]       = { false, false, false, false };
    static uint32_t press_ms[4]   = { 0, 0, 0, 0 };
    static bool     pa2_long_sent = false;
    static bool     pa5_long_sent = false;

    uint8_t ev = BTN_NONE;
    uint32_t istat = GPIO_ISTAT(GPIOA);

    for (uint8_t i = 0; i < 4u; i++) {
        bool pressed = (istat & masks[i]) != 0u;

        if (pressed && !down[i]) {
            down[i] = true;
            press_ms[i] = now_ms;
            if (i == 0u) pa2_long_sent = false;
            if (i == 3u) pa5_long_sent = false;
        } else if (pressed && down[i]) {
            if (i == 0u && !pa2_long_sent &&
                (now_ms - press_ms[0]) >= 1500u) {
                pa2_long_sent = true;
                ev |= BTN_LR_LONG;
            }
            if (i == 3u && !pa5_long_sent &&
                (now_ms - press_ms[3]) >= 1500u) {
                pa5_long_sent = true;
                ev |= BTN_START_LONG;
            }
        } else if (!pressed && down[i]) {
            down[i] = false;
            if ((now_ms - press_ms[i]) >= 25u) {
                if (i == 0u) {
                    if (!pa2_long_sent) ev |= BTN_LR_SHORT;
                } else if (i == 3u) {
                    if (!pa5_long_sent) ev |= BTN_SET;
                } else {
                    ev |= codes[i];
                }
            }
        }
    }
    return ev;
}

bool hw_watchdog_init(void) {
    rcu_osci_on(RCU_IRC40K);
    if (SUCCESS != rcu_osci_stab_wait(RCU_IRC40K)) {
        return false;
    }
    fwdgt_config(1875u, FWDGT_PSC_DIV64); /* 1875 / (40000 / 64) = 3.0 s */
    fwdgt_enable();
    return true;
}

void hw_watchdog_feed(void) {
    fwdgt_counter_reload();
}

void hw_set_lcd_power(bool on) {
    if (on) {
        gpio_bit_set(GPIOA, GPIO_PIN_6);
    } else {
        gpio_bit_reset(GPIOA, GPIO_PIN_6);
    }
}