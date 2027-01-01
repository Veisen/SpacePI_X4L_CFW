#include "gd32f30x.h"
#include <stdint.h>
#include <string.h>

/* Shodné s dryer_config.h */
#define PIN_PTC1_MASK       (1u << 9)     /* PA9  */
#define PIN_PTC2_MASK       (1u << 10)    /* PA10 */
#define PIN_FAN1_MASK       (1u << 0)     /* PB0  */
#define PIN_FAN2_MASK       (1u << 1)     /* PB1  */

#define BOOT_BAUDRATE       115200u
#define APP_BASE_ADDR       0x08002000u
#define APP_MAX_SIZE        (118u * 1024u) /* Poslední 2KB stránka vyhrazena pro NV config */
#define FLASH_PAGE_SIZE     2048u         /* GD32F303CB = 2KB stránky */
#define BOOT_MAGIC_ADDR     0x20007FF0u   /* Konec 32KB SRAM */
#define BOOT_MAGIC_VALUE    0xB007C0DEu
#define CHUNK_MAX           256u

typedef void (*pFunction)(void);

/* --- Bezpečnostní inicializace pinů hned po resetu --- */
static void boot_safe_gpio(void) {
    rcu_periph_clock_enable(RCU_GPIOA);
    rcu_periph_clock_enable(RCU_GPIOB);
    rcu_periph_clock_enable(RCU_AF);

    gpio_bit_reset(GPIOA, PIN_PTC1_MASK | PIN_PTC2_MASK);
    gpio_init(GPIOA, GPIO_MODE_OUT_PP, GPIO_OSPEED_2MHZ, PIN_PTC1_MASK | PIN_PTC2_MASK);

    gpio_bit_reset(GPIOB, PIN_FAN1_MASK | PIN_FAN2_MASK);
    gpio_init(GPIOB, GPIO_MODE_OUT_PP, GPIO_OSPEED_2MHZ, PIN_FAN1_MASK | PIN_FAN2_MASK);
}

/* --- Remapovaný USART0 na PB6 (TX) / PB7 (RX) --- */
static void boot_uart_init(void) {
    rcu_periph_clock_enable(RCU_USART0);
    gpio_pin_remap_config(GPIO_USART0_REMAP, ENABLE);

    gpio_init(GPIOB, GPIO_MODE_AF_PP, GPIO_OSPEED_50MHZ, GPIO_PIN_6);
    gpio_init(GPIOB, GPIO_MODE_IN_FLOATING, GPIO_OSPEED_50MHZ, GPIO_PIN_7);

    usart_deinit(USART0);
    usart_baudrate_set(USART0, BOOT_BAUDRATE);
    usart_word_length_set(USART0, USART_WL_8BIT);
    usart_stop_bit_set(USART0, USART_STB_1BIT);
    usart_parity_config(USART0, USART_PM_NONE);
    usart_receive_config(USART0, USART_RECEIVE_ENABLE);
    usart_transmit_config(USART0, USART_TRANSMIT_ENABLE);
    usart_enable(USART0);
}

static void uart_puts(const char *s) {
    while (*s) {
        while (RESET == usart_flag_get(USART0, USART_FLAG_TBE)) {}
        usart_data_transmit(USART0, (uint8_t)*s++);
    }
}

static int uart_getc_timeout(uint32_t loops) {
    while (loops--) {
        if (SET == usart_flag_get(USART0, USART_FLAG_RBNE)) {
            return (int)(usart_data_receive(USART0) & 0xFFu);
        }
    }
    return -1;
}

static int uart_read_line(char *buf, int max_len, uint32_t timeout_loops) {
    int n = 0;
    while (n < max_len - 1) {
        int c = uart_getc_timeout(timeout_loops);
        if (c < 0) return -1;
        if (c == '\r') continue;
        if (c == '\n') {
            buf[n] = '\0';
            return n;
        }
        buf[n++] = (char)c;
    }
    buf[n] = '\0';
    return n;
}

static int uart_read_exact(uint8_t *buf, uint32_t len, uint32_t timeout_loops) {
    for (uint32_t i = 0; i < len; i++) {
        int c = uart_getc_timeout(timeout_loops);
        if (c < 0) return -1;
        buf[i] = (uint8_t)c;
    }
    return 0;
}

/* --- Lehké parsery bez sscanf (šetří Flash) --- */
static const char *parse_dec(const char *p, uint32_t *out) {
    while (*p == ' ') p++;
    if (*p < '0' || *p > '9') return NULL;
    uint32_t v = 0;
    while (*p >= '0' && *p <= '9') {
        uint32_t digit = (uint32_t)(*p++ - '0');
        if (v > (UINT32_MAX - digit) / 10u) return NULL;
        v = v * 10u + digit;
    }
    *out = v;
    return p;
}

static const char *parse_hex(const char *p, uint32_t *out) {
    while (*p == ' ') p++;
    uint32_t v = 0;
    int digits = 0;
    while (*p) {
        uint32_t d;
        if (*p >= '0' && *p <= '9')      d = (uint32_t)(*p - '0');
        else if (*p >= 'a' && *p <= 'f') d = (uint32_t)(*p - 'a' + 10);
        else if (*p >= 'A' && *p <= 'F') d = (uint32_t)(*p - 'A' + 10);
        else break;
        v = (v << 4) | d;
        digits++;
        p++;
    }
    if (digits == 0) return NULL;
    *out = v;
    return p;
}

/* --- Standardní CRC32 --- */
static uint32_t crc32_calc(const uint8_t *data, uint32_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
        }
    }
    return ~crc;
}

/* --- Kontrola aplikace a skok na 0x08002000 --- */
static int app_is_valid(void) {
    uint32_t sp = *(volatile uint32_t *)APP_BASE_ADDR;
    uint32_t pc = *(volatile uint32_t *)(APP_BASE_ADDR + 4u);
    return (sp >= 0x20000000u && sp <= 0x20008000u) &&
           (pc >= APP_BASE_ADDR && pc < 0x08020000u);
}

static void jump_to_app(void) {
    uint32_t app_sp = *(volatile uint32_t *)APP_BASE_ADDR;
    uint32_t app_pc = *(volatile uint32_t *)(APP_BASE_ADDR + 4u);

    __disable_irq();
    usart_disable(USART0);
    SysTick->CTRL = 0;
    SysTick->LOAD = 0;
    SysTick->VAL  = 0;

    SCB->VTOR = APP_BASE_ADDR;
    __set_MSP(app_sp);
    __enable_irq();

    ((pFunction)app_pc)();
    while (1) {}
}

/* --- Flash operace (GD32F303CB = 2KB stránky) --- */
static int flash_erase_app(uint32_t size) {
    if (size == 0u || size > APP_MAX_SIZE) return -1;
    uint32_t pages = (size + FLASH_PAGE_SIZE - 1u) / FLASH_PAGE_SIZE;

    fmc_unlock();
    fmc_flag_clear(FMC_FLAG_BANK0_END | FMC_FLAG_BANK0_WPERR | FMC_FLAG_BANK0_PGERR);
    for (uint32_t i = 0; i < pages; i++) {
        if (fmc_page_erase(APP_BASE_ADDR + i * FLASH_PAGE_SIZE) != FMC_READY) {
            fmc_lock();
            return -1;
        }
    }
    fmc_lock();
    return 0;
}

static int flash_write_chunk(uint32_t offset, const uint8_t *data, uint32_t len) {
    if (len == 0u || len > APP_MAX_SIZE || (offset & 3u) != 0u ||
        offset > APP_MAX_SIZE - len) return -1;

    fmc_unlock();
    fmc_flag_clear(FMC_FLAG_BANK0_END | FMC_FLAG_BANK0_WPERR | FMC_FLAG_BANK0_PGERR);
    for (uint32_t i = 0; i < len; i += 4u) {
        uint32_t word = 0xFFFFFFFFu;
        uint32_t rem = len - i;
        memcpy(&word, data + i, (rem >= 4u) ? 4u : rem);
        if (fmc_word_program(APP_BASE_ADDR + offset + i, word) != FMC_READY) {
            fmc_lock();
            return -1;
        }
    }
    fmc_lock();
    return 0;
}

int main(void) {
    boot_safe_gpio();

    int forced = (*(volatile uint32_t *)BOOT_MAGIC_ADDR == BOOT_MAGIC_VALUE);
    *(volatile uint32_t *)BOOT_MAGIC_ADDR = 0u;

    if (!forced && app_is_valid()) {
        jump_to_app();
    }

    boot_uart_init();
    uart_puts("BOOT READY\n");

    char line[64];
    uint8_t chunk[CHUNK_MAX];

    for (;;) {
        int n = uart_read_line(line, sizeof(line), 25000000u);
        if (n <= 0) {
            uart_puts("BOOT READY\n");
            continue;
        }

        if (strncmp(line, "PING", 4) == 0) {
            uart_puts("PONG\n");
        } else if (strncmp(line, "ERASE ", 6) == 0) {
            uint32_t sz = 0;
            if (!parse_dec(line + 6, &sz) || flash_erase_app(sz) != 0) {
                uart_puts("ERR ERASE\n");
            } else {
                uart_puts("OK\n");
            }
        } else if (strncmp(line, "WRITE ", 6) == 0) {
            uint32_t off = 0, len = 0, crc_exp = 0;
            const char *p = parse_dec(line + 6, &off);
            if (p) p = parse_dec(p, &len);
            if (p) p = parse_hex(p, &crc_exp);

            if (!p || len == 0 || len > CHUNK_MAX) {
                uart_puts("ERR ARGS\n");
                continue;
            }
            if (uart_read_exact(chunk, len, 6000000u) != 0) {
                uart_puts("ERR TIMEOUT\n");
                continue;
            }
            if (crc32_calc(chunk, len) != crc_exp) {
                uart_puts("ERR CRC\n");
                continue;
            }
            uart_puts((flash_write_chunk(off, chunk, len) == 0) ? "OK\n" : "ERR FLASH\n");
        } else if (strncmp(line, "GO", 2) == 0) {
            if (app_is_valid()) {
                uart_puts("OK\n");
                for (volatile int d = 0; d < 200000; d++) {}
                NVIC_SystemReset();
            } else {
                uart_puts("ERR NOAPP\n");
            }
        } else {
            uart_puts("ERR CMD\n");
        }
    }
}