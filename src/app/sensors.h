#pragma once
#include <stdint.h>
#include "safety.h"

/* Ukazatel a délka pro DMA0_CH0MADDR / DMA0_CH0CNT v hw_init() */
volatile uint32_t *sensors_get_adc_dma_buf(void);
uint32_t sensors_get_adc_dma_count(void);

/* Přímá náhrada původního extern void sensors_poll(dryer_state_t *st) */
void sensors_poll(dryer_state_t *st);