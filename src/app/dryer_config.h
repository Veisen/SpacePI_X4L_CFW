#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "gd32f30x.h"

/* Pinout Dryer_Pro_V14 */
#define PIN_PTC_LEFT_MASK   (1u << 9)   /* PA9, aktivní HIGH */
#define PIN_PTC_RIGHT_MASK  (1u << 10)  /* PA10, aktivní HIGH */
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
#define FAN_LEAD_MS         3000u
#define FAN_AFTERRUN_MIN_MS 60000u
#define FAN_AFTERRUN_MAX_MS 900000u
#define FAN_AFTERRUN_NTC_DECIC 450
#define HEATER_OFF_CHECK_DELAY_MS 90000u
#define HEATER_STUCK_MIN_NTC_DECIC 600
#define HEATER_STUCK_RISE_DECIC 100
#define HEATER_NO_RISE_TIMEOUT_MS 180000u
#define HEATER_NO_RISE_MIN_PWM 400
#define HEATER_NO_RISE_MIN_DECIC 30

/* Bezpečnostní a provozní limity */
#define SOFT_TEMP_MAX_C        70.0f    /* Výchozí ABS/PC strop */
#define HARD_CUTOFF_C          85.0f    /* Výchozí havarijní strop komory v GD32 */
#define SOFT_TEMP_OVERRIDE_C   90.0f    /* High-Temp Override strop */
#define HARD_CUTOFF_OVERRIDE_C 105.0f   /* High-Temp Override havarijní strop komory */
#define PING_TIMEOUT_MS        5000u    /* Ztráta ESP32 -> přepnutí na lokální ovládání */
#define DEFAULT_TTL_S          120u
#define RH_FINISH_DEFAULT_PCT  20.0f
#define RH_FINISH_MIN_PCT      5.0f
#define RH_FINISH_MAX_PCT      60.0f
#define SENSOR_TEMP_CAL_LIMIT_C 5.0f
#define SENSOR_RH_CAL_LIMIT_PCT 15.0f
#define PRESET_MAX_COUNT       12u
#define PRESET_DEFAULT_COUNT   4u
#define PRESET_LABEL_MAX       6u
#define RH_FINISH_MAX_EXTRA_S  (4u * 3600u)
#define DRY_PREHEAT_TIMEOUT_S  (4u * 3600u)
#define DRY_PREHEAT_STABLE_S   30u
#define RH_FINISH_STABLE_S     300u
#define RH_HOLD_HYSTERESIS_PCT 5.0f
#define RH_HOLD_RESUME_STABLE_S 30u
#define LCD_BOOT_DELAY_MS      110u     /* ~0x6E z původního FW */
#define LCD_REFRESH_MS         350u     /* Neblokující refresh */

/* Verze FW a sdílená konfigurace bootloaderu (GD32F303CB: 128KB Flash, 32KB SRAM) */
#define FW_VERSION_STR      "X4L-1.4.17"
#define APP_BASE_ADDR       0x08002000u   /* +8 KB pro bootloader */
#define APP_MAX_SIZE        (118u * 1024u)
#define CFG_FLASH_ADDR      0x0801F800u   /* Poslední 2KB stránka Flash (mimo OTA) */
#define FLASH_PAGE_SIZE     2048u         /* GD32F303CB má 2KB stránky */
#define BOOT_MAGIC_ADDR     0x20007FF0u   /* Konec 32KB SRAM */
#define BOOT_MAGIC_VALUE    0xB007C0DEu

/* Jednotky velké teploty v byte 13: stupeň + spodní C / prostřední F segment. */
#define LCD_UNIT_BYTE       13u
#define LCD_UNIT_C_MASK     0x03u
#define LCD_UNIT_F_MASK     0x06u
