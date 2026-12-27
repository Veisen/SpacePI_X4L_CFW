#pragma once
#include <stdint.h>
#include "safety.h"

void proto_uart_feed_line(const char *line, dryer_state_t *st, uint32_t now_ms);