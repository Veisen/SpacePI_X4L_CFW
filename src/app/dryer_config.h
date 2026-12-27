#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "gd32f30x.h"

/* Pinout Dryer_Pro_V14 */
#define PIN_PTC1_MASK       (1u << 9)   /* PA9, aktivní HIGH */
#define PIN_PTC2_MASK       (1u << 10)  /* PA10, aktivní HIGH */
#define PIN_FAN1_MASK       (1u << 0)   /* PB0 */
#define PIN_FAN2_MASK       (1u << 1)   /* PB1 */
#define PIN_LCD_SCL_MASK    (1u << 10)  /* PB10 = 0x400 */
#define PIN_LCD_SDA_MASK    (1u << 11)  /* PB11 = 0x800 */

#define UART_BAUDRATE       115200u     /* USART0 remap PB6/PB7 */

/* NTC / ADC0 + DMA0 (dle FUN_08000c80 a FUN_080011e8) */
#define NTC_SAMPLES_PER_CH  15u         /* 30x uint32_t v cirkulárním DMA */
#define NTC_PULLUP_OHM      4700u       /* 0x125C k 3.3 V */
#define ADC_FULL_SCALE      4096u       /* 0x1000 */
#define NTC_FAULT_RAW       ((int16_t)-32768) /* -0x8000 */
#define NTC_OVERTEMP_DECIC  1400        /* 0x578 = 140.0 °C (OEM limit NTC) */
#define NTC_ARM_DELAY_MS    5000u       /* náběhová prodleva z originálu */

/* Bezpečnostní a provozní limity */
#define SOFT_TEMP_MAX_C        70.0f    /* Výchozí ABS/PC strop */
#define HARD_CUTOFF_C          85.0f    /* Výchozí havarijní strop komory v GD32 */
#define SOFT_TEMP_OVERRIDE_C   90.0f    /* High-Temp Override strop */
#define HARD_CUTOFF_OVERRIDE_C 105.0f   /* High-Temp Override havarijní strop komory */
#define PING_TIMEOUT_MS        5000u    /* Ztráta ESP32 -> přepnutí na lokální ovládání */
#define DEFAULT_TTL_S          120u
#define LCD_BOOT_DELAY_MS      110u     /* ~0x6E z původního FW */
#define LCD_REFRESH_MS         350u     /* Neblokující refresh */

/* Verze FW a sdílená konfigurace bootloaderu (GD32F303CB: 128KB Flash, 32KB SRAM) */
#define FW_VERSION_STR      "X4L-1.0.0"
#define APP_BASE_ADDR       0x08002000u   /* +8 KB pro bootloader */
#define APP_MAX_SIZE        (120u * 1024u)
#define FLASH_PAGE_SIZE     2048u         /* GD32F303CB má 2KB stránky */
#define BOOT_MAGIC_ADDR     0x20007FF0u   /* Konec 32KB SRAM */
#define BOOT_MAGIC_VALUE    0xB007C0DEu

/* Pozice segmentu °F na LCD (ověř přes UART příkaz: LCDTEST <byte> <mask>) */
#define LCD_UNIT_F_BYTE     13u
#define LCD_UNIT_F_MASK     0x01u
