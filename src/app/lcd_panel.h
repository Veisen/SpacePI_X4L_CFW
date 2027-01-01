#pragma once
#include <stdint.h>
#include "safety.h"

typedef enum {
    LCD_EDIT_NONE   = 0,
    LCD_EDIT_TEMP   = 1,
    LCD_EDIT_TIME   = 2,
    LCD_EDIT_PRESET = 3,
    LCD_EDIT_RH_FINISH = 4,
    LCD_EDIT_RH_TARGET = 5,
    LCD_EDIT_CONTINUOUS = 6,
    LCD_EDIT_UNIT = 7,
    LCD_EDIT_LANG = 8
} lcd_edit_mode_t;

typedef enum {
    LCD_LANG_CS = 0,
    LCD_LANG_EN,
    LCD_LANG_DE,
    LCD_LANG_PL,
    LCD_LANG_SK,
    LCD_LANG_RU,
    LCD_LANG_FR,
    LCD_LANG_ES
} lcd_language_t;

void lcd_panel_set_edit(uint8_t ch, lcd_edit_mode_t mode, float preview_temp_c,
                        uint32_t preview_dur_s, bool rh_finish_enabled,
                        float rh_target_pct, bool continuous,
                        const char *preview_label);

void lcd_panel_init_start(uint32_t now_ms);
void lcd_panel_tick(const dryer_state_t *st, uint32_t now_ms);
void lcd_panel_select_zone(uint8_t zone, uint32_t now_ms);

void lcd_panel_set_fahrenheit(bool en);
bool lcd_panel_is_fahrenheit(void);
void lcd_panel_set_language(lcd_language_t language);
lcd_language_t lcd_panel_get_language(void);