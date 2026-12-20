#include <stddef.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include "ff.h"
#include "aci.h"
#include "device_config.h"

device_config_t device_config;
static FATFS config_fs;
static FIL config_file;

static char *trim(char *s)
{
    while (isspace((unsigned char)*s)) ++s;
    size_t n = strlen(s);
    while (n && isspace((unsigned char)s[n - 1])) s[--n] = '\0';
    return s;
}

static void parse_setting(char *line, device_config_t *config)
{
    char *comment = strpbrk(line, "#;");
    if (comment) *comment = '\0';
    char *equals = strchr(line, '=');
    if (!equals) return;
    *equals++ = '\0';
    char *key = trim(line), *value = trim(equals);
    bool enabled;
    if (!strcasecmp(value, "ON")) enabled = true;
    else if (!strcasecmp(value, "OFF")) enabled = false;
    else return;
    if (!strcasecmp(key, "ACIA")) config->acia = enabled;
    else if (!strcasecmp(key, "LED_LATCH")) config->led_latch = enabled;
}

void device_config_load(void)
{
    device_config = (device_config_t){0};
    if (f_mount(&config_fs, "0:", 1) != FR_OK) {
        f_mount(NULL, "0:", 0);
        return;
    }
    if (f_open(&config_file, APPLE1_ROOT "/CONFIG.INI", FA_READ) == FR_OK) {
        device_config_t parsed = {0};
        char line[96], chunk[64];
        size_t used = 0;
        bool overflow = false;
        UINT count;
        FRESULT result;
        while ((result = f_read(&config_file, chunk, sizeof chunk, &count)) == FR_OK && count) {
            for (UINT i = 0; i < count; ++i) {
                char c = chunk[i];
                if (c == '\n' || c == '\r') {
                    if (!overflow && used) { line[used] = '\0'; parse_setting(line, &parsed); }
                    used = 0;
                    overflow = false;
                } else if (used < sizeof line - 1) line[used++] = c;
                else overflow = true;
            }
        }
        if (result == FR_OK) {
            if (!overflow && used) { line[used] = '\0'; parse_setting(line, &parsed); }
            device_config = parsed;
        }
        f_close(&config_file);
    }
    f_mount(NULL, "0:", 0);
}
