#pragma once
#include <stdint.h>
#include <stdbool.h>
typedef unsigned int uint;
#define GPIO_OUT 1
#define GPIO_IN  0
enum { GPIO_IRQ_LEVEL_LOW = 1, GPIO_IRQ_LEVEL_HIGH = 2, GPIO_IRQ_EDGE_FALL = 4, GPIO_IRQ_EDGE_RISE = 8 };
/* test hooks (weak: a test may define its own) */
__attribute__((weak)) int      stub_gpio_level[32] = { [0 ... 31] = 1 };   /* pins read high (pulled up) */
__attribute__((weak)) uint32_t stub_gpio_events[32];
__attribute__((weak)) int    (*stub_gpio_get_hook)(uint pin);
__attribute__((weak)) void   (*stub_tick_hook)(void);                      /* called once per NMI poll */
static inline void gpio_init(uint p){(void)p;}
static inline void gpio_put(uint p,bool v){(void)p;(void)v;}
static inline void gpio_set_dir(uint p,bool o){(void)p;(void)o;}
static inline void gpio_pull_up(uint p){(void)p;}
static inline bool gpio_get(uint p){ return stub_gpio_get_hook ? stub_gpio_get_hook(p) : stub_gpio_level[p]; }
static inline uint32_t gpio_get_irq_event_mask(uint p){ if (stub_tick_hook) stub_tick_hook(); return stub_gpio_events[p]; }
static inline void gpio_acknowledge_irq(uint p,uint32_t m){ stub_gpio_events[p] &= ~m; }
