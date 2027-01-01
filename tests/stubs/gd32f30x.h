#pragma once
#include <stdint.h>

/* Minimal host-test stub for GD32 SPL symbols referenced by weak GPIO defaults. */
#define GPIOA ((uint32_t)0u)
#define GPIOB ((uint32_t)0u)

static inline void gpio_bit_set(uint32_t port, uint32_t pin) {
    (void)port;
    (void)pin;
}

static inline void gpio_bit_reset(uint32_t port, uint32_t pin) {
    (void)port;
    (void)pin;
}
