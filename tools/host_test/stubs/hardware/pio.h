#pragma once
#include <stdint.h>
#include <stdbool.h>
typedef unsigned int uint;
typedef struct pio_hw *PIO;
#define pio0 ((PIO)0x50200000)
#define pio1 ((PIO)0x50300000)
typedef struct { uint32_t clkdiv, execctrl, shiftctrl, pinctrl; } pio_sm_config;
typedef struct { const uint16_t *instructions; uint8_t length; int8_t origin; } pio_program_t;
enum pio_src_dest { pio_pins, pio_x, pio_y };
static inline bool pio_can_add_program(PIO p,const pio_program_t*g){(void)p;(void)g;return true;}
static inline uint  pio_add_program(PIO p,const pio_program_t*g){(void)p;(void)g;return 0;}
static inline void  pio_remove_program(PIO p,const pio_program_t*g,uint o){(void)p;(void)g;(void)o;}
static inline int   pio_claim_unused_sm(PIO p,bool r){(void)p;(void)r;return 0;}
static inline void  pio_sm_unclaim(PIO p,uint s){(void)p;(void)s;}
static inline void  pio_gpio_init(PIO p,uint pin){(void)p;(void)pin;}
static inline void  sm_config_set_sideset_pins(pio_sm_config*c,uint b){(void)c;(void)b;}
static inline void  sm_config_set_out_pins(pio_sm_config*c,uint b,uint n){(void)c;(void)b;(void)n;}
static inline void  sm_config_set_set_pins(pio_sm_config*c,uint b,uint n){(void)c;(void)b;(void)n;}
static inline void  sm_config_set_in_pins(pio_sm_config*c,uint b){(void)c;(void)b;}
static inline void  sm_config_set_out_shift(pio_sm_config*c,bool a,bool b,uint n){(void)c;(void)a;(void)b;(void)n;}
static inline void  sm_config_set_in_shift(pio_sm_config*c,bool a,bool b,uint n){(void)c;(void)a;(void)b;(void)n;}
static inline void  sm_config_set_clkdiv(pio_sm_config*c,float d){(void)c;(void)d;}
static inline void  pio_sm_init(PIO p,uint s,uint pc,const pio_sm_config*c){(void)p;(void)s;(void)pc;(void)c;}
static inline void  pio_sm_set_consecutive_pindirs(PIO p,uint s,uint b,uint n,bool o){(void)p;(void)s;(void)b;(void)n;(void)o;}
static inline void  pio_sm_set_pins_with_mask(PIO p,uint s,uint32_t v,uint32_t m){(void)p;(void)s;(void)v;(void)m;}
static inline void  pio_sm_set_pindirs_with_mask(PIO p,uint s,uint32_t v,uint32_t m){(void)p;(void)s;(void)v;(void)m;}
static inline void  pio_sm_exec(PIO p,uint s,uint i){(void)p;(void)s;(void)i;}
static inline uint  pio_encode_set(enum pio_src_dest d,uint v){(void)d;return v;}
static inline void  pio_sm_set_enabled(PIO p,uint s,bool e){(void)p;(void)s;(void)e;}
__attribute__((weak)) void (*stub_put_hook)(uint32_t);
static inline void  pio_sm_put_blocking(PIO p,uint s,uint32_t d){(void)p;(void)s; if (stub_put_hook) stub_put_hook(d);}
static inline uint32_t pio_sm_get(PIO p,uint s){(void)p;(void)s;return 0;}
static inline bool  pio_sm_is_rx_fifo_empty(PIO p,uint s){(void)p;(void)s;return false;}
__attribute__((weak)) int (*stub_tx_empty_hook)(void);
static inline bool  pio_sm_is_tx_fifo_empty(PIO p,uint s){(void)p;(void)s;return stub_tx_empty_hook ? stub_tx_empty_hook() : true;}
