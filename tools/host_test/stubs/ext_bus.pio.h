#pragma once
#include "hardware/pio.h"
static const uint16_t ext_bus_program_instructions[1]={0};
static const pio_program_t ext_bus_program={ext_bus_program_instructions,1,-1};
static inline pio_sm_config ext_bus_program_get_default_config(uint o){(void)o;pio_sm_config c={0};return c;}
#define ext_bus_wrap_target 0
#define ext_bus_wrap 27
#define ext_bus_offset_bus_start 0u
#define ext_bus_PHI2_GPIO 14
static const pio_program_t ext_phi2_program={ext_bus_program_instructions,1,-1};
static inline pio_sm_config ext_phi2_program_get_default_config(uint o){(void)o;pio_sm_config c={0};return c;}
