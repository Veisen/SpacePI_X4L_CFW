#pragma once
#include <stdint.h>
#include "safety.h"
#include "presets.h"

void proto_uart_feed_line(const char *line, dryer_state_t *st, uint32_t now_ms,
                          dryer_preset_t presets[PRESET_MAX_COUNT],
                          uint8_t *preset_count);