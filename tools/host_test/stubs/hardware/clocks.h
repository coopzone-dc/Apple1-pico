#pragma once
#include <stdint.h>
#include <stdbool.h>
enum { clk_sys = 5 };
static inline uint32_t clock_get_hz(int c){(void)c;return 125000000;}
static inline bool set_sys_clock_khz(uint32_t k,bool r){(void)k;(void)r;return true;}
