#ifndef DEVICE_CONFIG_H
#define DEVICE_CONFIG_H

#include <stdbool.h>

typedef struct {
    bool acia;
    bool led_latch;
} device_config_t;

extern device_config_t device_config;

/* Read once before USB initialization. Missing or invalid settings default off. */
void device_config_load(void);

#endif
