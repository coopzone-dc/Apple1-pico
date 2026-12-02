#pragma once
#include <stdint.h>
typedef unsigned int uint;
static inline void adc_init(void){}
static inline void adc_gpio_init(uint p){(void)p;}
static inline void adc_select_input(uint i){(void)i;}
static inline uint16_t adc_read(void){ return 2048; }
