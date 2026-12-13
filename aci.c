/*
 * aci.c - "tape" commands on an SD card AND physical cassette audio (GPIO 0 / GPIO 26).
 *
 * Type C100R in the Woz Monitor to get the '*' prompt of the cassette interface:
 *
 *     *100.200W 500.600W FILE.DAT [AUTO] [ENTRY addr]  write ranges and optional metadata
 *     *100.200R FILE.DAT                  read the SD file into the range(s)
 *     *100.200W                           write the ranges to physical cassette (GPIO 0)
 *     *100.200R                           read from physical cassette (GPIO 26 / ADC0)
 *     *R [FILE.DAT]                       read from SD, ranges taken from FILE.MAP (or TAPE.MAP)
 *     *L                                  list SD tapes that have a .MAP file (also: DIR)
 *     *M OLD.DAT NEW.DAT                 rename an SD tape and its .MAP file
 *     *D FILE.DAT                         delete an SD tape and its .MAP file
 *     *?                                  help
 *     *                                   (blank line) back to the Woz Monitor
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "pico/stdlib.h"
#include "hardware/adc.h"
#include "ff.h"
#include "aci.h"

#define ACI_DEFAULT_NAME "TAPE.DAT"
#define ACI_TAPE_DIR     APPLE1_ROOT "/tape"    /* APPLE1_ROOT comes from aci.h / -DAPPLE1_ROOT= */
#define ACI_LINE_MAX     96
#define ACI_MAX_RANGES   32

/* Physical cassette interface pins (first available digital & ADC pins) */
#define TAPE_OUT_PIN        0     /* GP0  -> via 1uF-10uF cap + divider to MIC/Line-In */
#define TAPE_IN_PIN         26    /* GP26 (ADC0) -> biased at 1.65V, cap-coupled to EAR */
#define TAPE_IN_ADC_CHAN    0
#define TAPE_ADC_HYSTERESIS 25    /* ~20 mV noise margin; capture the weak low excursion at tape end */
#define TAPE_ADC_SETTLE_US  1000  /* Allow GP26's biased input and ADC mux to settle */
#define TAPE_ADC_PRIME_READS 16  /* Discard initial conversions after ADC setup */
#define TAPE_LEADER_GUARD_US  7500000ULL /* Ignore early sync-like glitches for 7.5 s after leader lock */
#define TAPE_SYNC_MIN_HALF_US 150u
#define TAPE_SYNC_MAX_HALF_US 350u
#define TAPE_SYNC_TAIL_MIN_US 400u
#define TAPE_SYNC_TAIL_MAX_US 600u
#define TAPE_TIMEOUT_US     30000000ULL /* 30 s after RETURN for the leader tone to appear */
#define TAPE_SYNC_TIMEOUT_US 30000000ULL /* once the leader is locked, up to 30 s more for the sync pulse
                                            (the leader lasts 10 s, and we may lock on early in it) */

typedef struct { uint16_t start, end; } range_t;
typedef struct { int32_t q16; } tape_midpoint_t;

/* Static, not on the stack: FatFs objects are large and the Pico stack is small. */
static FATFS   fs;
static FIL     fil;
static DIR     dir;
static FILINFO fno;
static uint8_t buf[256];
static char    line[ACI_LINE_MAX + 1];
static char    mapname[ACI_LINE_MAX + sizeof fno.fname + 8];
static char    mappath[sizeof mapname + sizeof ACI_TAPE_DIR + 4];
static char    path[ACI_LINE_MAX + sizeof fno.fname + sizeof ACI_TAPE_DIR + 4];
static char    mapbuf[512];                        /* .MAP text (we write <= 32*11 + 8 bytes) */
static range_t maprg[ACI_MAX_RANGES];              /* ranges parsed by read_map() */
static bool    map_auto;                           /* true if .MAP contains AUTO flag */
static int32_t map_entry = -1;                     /* optional ENTRY address from .MAP */

static void say(const aci_host_t *h, const char *s) { while (*s) h->put_char(*s++); }

static void fail(const aci_host_t *h, const char *why)
{
    say(h, "ERR ");
    say(h, why);
    h->put_char('\r');
}

static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

/* Strictly  H{1,4} . H{1,4} (W|R)  ->  true, else the token is not a range. */
static bool parse_range(const char *t, range_t *r, char *op)
{
    unsigned v = 0, n = 0;
    int d;
    while ((d = hexval(*t)) >= 0) { v = (v << 4) | (unsigned)d; t++; n++; }
    if (n < 1 || n > 4 || *t != '.') return false;
    r->start = (uint16_t)v;
    t++;
    v = 0; n = 0;
    while ((d = hexval(*t)) >= 0) { v = (v << 4) | (unsigned)d; t++; n++; }
    if (n < 1 || n > 4) return false;
    r->end = (uint16_t)v;
    char c = *t;
    if (c >= 'a' && c <= 'z') c -= 0x20;
    if ((c != 'W' && c != 'R') || t[1] != '\0') return false;
    *op = c;
    return true;
}

/* A bare 1-4 digit hexadecimal address used by the ENTRY save option. */
static bool parse_addr(const char *t, int32_t *addr)
{
    unsigned v = 0, n = 0;
    int d;
    while ((d = hexval(*t)) >= 0) { v = (v << 4) | (unsigned)d; t++; n++; }
    if (n < 1 || n > 4 || *t != '\0') return false;
    *addr = (int32_t)v;
    return true;
}

/* ---- physical cassette audio routines (Apple-1 ACI 1000/2000 Hz FSK) ------- */

static inline void tape_led_toggle(void)
{
#ifdef PICO_DEFAULT_LED_PIN
    gpio_xor_mask(1u << PICO_DEFAULT_LED_PIN);
#endif
}

static inline void tape_write_cycle(uint32_t half_period_us)
{
    gpio_put(TAPE_OUT_PIN, 1);
    sleep_us(half_period_us);
    gpio_put(TAPE_OUT_PIN, 0);
    sleep_us(half_period_us);
}

static const char *tape_audio_write(const aci_host_t *h, const range_t *rg, unsigned nr)
{
    gpio_init(TAPE_OUT_PIN);
    gpio_set_dir(TAPE_OUT_PIN, GPIO_OUT);
    gpio_put(TAPE_OUT_PIN, 0);

    /* 1. 10-second leader tone at 1000 Hz (10,000 cycles * 1000 us) */
    for (unsigned i = 0; i < 10000; i++) {
        tape_write_cycle(500);
    }

    /* 2. Sync bit: one half-cycle at 2000 Hz (250 us) + one half-cycle at 1000 Hz (500 us) */
    gpio_put(TAPE_OUT_PIN, 1);
    sleep_us(250);
    gpio_put(TAPE_OUT_PIN, 0);
    sleep_us(500);

    /* 3. Write all ranges back-to-back, MSB first ('1' = 1000 Hz, '0' = 2000 Hz) */
    uint32_t byte_count = 0;
    for (unsigned i = 0; i < nr; i++) {
        for (uint32_t addr = rg[i].start; addr <= rg[i].end; addr++) {
            uint8_t byte = h->read((uint16_t)addr);
            if ((byte_count++ & 3u) == 0u) {
                tape_led_toggle();
            }
            for (int bit = 7; bit >= 0; bit--) {
                if ((byte >> bit) & 1) {
                    tape_write_cycle(500);
                } else {
                    tape_write_cycle(250);
                }
            }
        }
    }

    /* Trailing stop cycle so the final bit (bit 0 of the last byte) has a clean rising edge */
    tape_write_cycle(250);

    gpio_put(TAPE_OUT_PIN, 0);
    return NULL;
}

/* Measure the resting DC midpoint on GP26 over ~20 ms (covers 20 cycles of 1 kHz if tone is playing) */
static uint16_t tape_calibrate_midpoint(void)
{
    uint32_t sum   = 0;
    const unsigned samples = 400;

    for (unsigned i = 0; i < samples; i++) {
        uint16_t s = adc_read();
        sum += s;
        sleep_us(50);
    }

    /* Use the mean for both active and idle input. The min/max midpoint is
     * sensitive to asymmetric waveforms and occasional startup excursions;
     * averaging across 400 samples (~20 ms) tracks the biased signal midpoint. */
    return (uint16_t)(sum / samples);
}

static inline uint16_t tape_midpoint_value(const tape_midpoint_t *midpoint)
{
    return (uint16_t)(midpoint->q16 >> 16);
}

static inline void tape_midpoint_track(tape_midpoint_t *midpoint, uint16_t sample)
{
    /* 1/65536 IIR update per ADC sample (~130 ms time constant at full ADC
     * polling rate): follow slow DC drift without following the audio cycles. */
    int32_t error = ((int32_t)sample << 16) - midpoint->q16;
    midpoint->q16 += error / 65536;
}

/* Measure a cycle between matching-polarity edges, using the fixed data-phase
 * midpoint. This keeps bit timing independent of the input signal polarity. */
static uint32_t tape_wait_cycle_edge(bool *state, bool edge_level,
                                     uint16_t midpoint, uint64_t deadline_us)
{
    uint64_t t0 = time_us_64();
    uint16_t low_thresh = (midpoint > TAPE_ADC_HYSTERESIS)
                        ? (midpoint - TAPE_ADC_HYSTERESIS) : 0;
    uint16_t high_thresh = midpoint + TAPE_ADC_HYSTERESIS;

    if (edge_level) {
        while (*state) {
            if (time_us_64() >= deadline_us) return 0;
            if (adc_read() < low_thresh) *state = false;
        }
        while (!*state) {
            if (time_us_64() >= deadline_us) return 0;
            if (adc_read() > high_thresh) {
                *state = true;
                return (uint32_t)(time_us_64() - t0);
            }
        }
    } else {
        while (!*state) {
            if (time_us_64() >= deadline_us) return 0;
            if (adc_read() > high_thresh) *state = true;
        }
        while (*state) {
            if (time_us_64() >= deadline_us) return 0;
            if (adc_read() < low_thresh) {
                *state = false;
                return (uint32_t)(time_us_64() - t0);
            }
        }
    }
    return 0;
}

/* Measure a single half-cycle (next zero-crossing in either direction); returns elapsed us, or 0 on timeout. */
static uint32_t tape_wait_half_cycle(bool *state, tape_midpoint_t *midpoint,
                                     uint64_t deadline_us)
{
    uint64_t t0 = time_us_64();

    while (time_us_64() < deadline_us) {
        uint16_t sample = adc_read();
        uint16_t mid = tape_midpoint_value(midpoint);
        uint16_t low_thresh  = (mid > TAPE_ADC_HYSTERESIS) ? (mid - TAPE_ADC_HYSTERESIS) : 0;
        uint16_t high_thresh = mid + TAPE_ADC_HYSTERESIS;
        if (*state && sample < low_thresh) {
            *state = false;
            tape_midpoint_track(midpoint, sample);
            return (uint32_t)(time_us_64() - t0);
        } else if (!*state && sample > high_thresh) {
            *state = true;
            tape_midpoint_track(midpoint, sample);
            return (uint32_t)(time_us_64() - t0);
        }
        tape_midpoint_track(midpoint, sample);
    }
    return 0;
}

static const char *tape_audio_read(const aci_host_t *h, const range_t *rg, unsigned nr)
{
    adc_init();
    adc_gpio_init(TAPE_IN_PIN);
    adc_select_input(TAPE_IN_ADC_CHAN);

    /* The first ADC conversions after cold start or channel setup can reflect
     * the ADC mux/input settling rather than the tape waveform.  Let the
     * externally biased GP26 input settle, then discard several conversions
     * before using samples to estimate the midpoint. */
    sleep_us(TAPE_ADC_SETTLE_US);
    for (unsigned i = 0; i < TAPE_ADC_PRIME_READS; i++) {
        (void)adc_read();
    }

    tape_midpoint_t midpoint = { .q16 = (int32_t)tape_calibrate_midpoint() << 16 };
    uint64_t deadline = time_us_64() + TAPE_TIMEOUT_US;
    bool state = (adc_read() > tape_midpoint_value(&midpoint));

    /* 1. Lock onto the 1000 Hz leader tone (~100 consecutive half-cycles around 500 us) */
    unsigned leader_half_cycles = 0;
    while (leader_half_cycles < 100) {
        uint32_t dt = tape_wait_half_cycle(&state, &midpoint, deadline);
        if (dt == 0) return "TIMEOUT";
        if (dt > 375 && dt < 750) {
            leader_half_cycles++;
        } else {
            leader_half_cycles = 0;
        }
    }
    /* Ignore sync-like glitches for a fixed guard interval after initial
     * leader lock. Keep tracking edges, but don't restart the guard for an
     * occasional malformed half-cycle in the first signal after cold start. */
    uint64_t sync_guard_deadline = time_us_64() + TAPE_LEADER_GUARD_US;
    while (time_us_64() < sync_guard_deadline) {
        uint32_t dt = tape_wait_half_cycle(&state, &midpoint, deadline);
        if (dt == 0) return "TIMEOUT";
    }

    /* The leader runs ~10 s and we may have locked on almost at its start, so the sync pulse
     * can still be several seconds away: restart the deadline instead of reusing the one that
     * was meant for the leader to appear. */
    deadline = time_us_64() + TAPE_SYNC_TIMEOUT_US;
    bool data_edge_level = false;

    /* 2. Detect the sync signature: a short (~250 us) half-cycle followed by
     * the normal ~500 us half-cycle. Requiring both halves rejects isolated
     * glitches during the long leader, which otherwise make the remaining
     * 1000 Hz leader decode as a run of $FF data bytes. */
    for (;;) {
        uint32_t dt = tape_wait_half_cycle(&state, &midpoint, deadline);
        if (dt == 0) return "TIMEOUT";
        /* Cassette playback circuitry may invert the waveform. Accept either
         * edge polarity, but validate the full short/long sync pair. */
        if (dt > TAPE_SYNC_MIN_HALF_US && dt < TAPE_SYNC_MAX_HALF_US) {
            uint32_t tail_dt = tape_wait_half_cycle(&state, &midpoint, deadline);
            if (tail_dt == 0) return "TIMEOUT";
            if (tail_dt > TAPE_SYNC_TAIL_MIN_US && tail_dt < TAPE_SYNC_TAIL_MAX_US) {
                data_edge_level = state;
                break;
            }
        }
    }

    /* 3. Read all ranges back-to-back, MSB first, using matching-polarity cycles. */
    /* Lock the midpoint at sync. Tracking during the data stream would make
     * a duty-cycle-biased run of 1s or 0s pull the threshold toward the signal. */
    uint16_t data_midpoint = tape_midpoint_value(&midpoint);
    uint32_t byte_count = 0;
    for (unsigned i = 0; i < nr; i++) {
        for (uint32_t addr = rg[i].start; addr <= rg[i].end; addr++) {
            uint8_t byte = 0;
            deadline = time_us_64() + 2000000ULL;
            for (int bit = 7; bit >= 0; bit--) {
                uint32_t period = tape_wait_cycle_edge(&state, data_edge_level,
                                                       data_midpoint, deadline);
                if (period == 0) return "TAPE ERR";
                /* 1000 Hz ('1') = ~1000 us, 2000 Hz ('0') = ~500 us; threshold at 750 us */
                if (period > 750) {
                    byte |= (uint8_t)(1u << bit);
                }
            }
            h->write((uint16_t)addr, byte);
            if ((byte_count++ & 3u) == 0u) {
                tape_led_toggle();
            }
        }
    }

    return NULL;
}

/* ---- range ("map") file that accompanies each tape file ------------------ */

/* Extension (text after the last '.' of the final path component), or NULL. */
static const char *ext_of(const char *name)
{
    const char *dot = NULL;
    for (const char *p = name; *p; p++) {
        if (*p == '/' || *p == '\\') dot = NULL;
        else if (*p == '.') dot = p;
    }
    return dot ? dot + 1 : NULL;
}

static bool is_map_name(const char *name)
{
    const char *e = ext_of(name);
    return e && !strcasecmp(e, "MAP");
}

/* FILE.DAT -> FILE.MAP, FILE -> FILE.MAP */
static void map_name(const char *name, char *out, size_t size)
{
    const char *e = ext_of(name);
    size_t base = e ? (size_t)(e - name - 1) : strlen(name);
    if (base > size - 5) base = size - 5;
    memcpy(out, name, base);
    strcpy(out + base, ".MAP");
}

/* "NAME" -> "<APPLE1_ROOT>/tape/NAME" */
static void tape_path(char *out, size_t size, const char *name)
{
    snprintf(out, size, ACI_TAPE_DIR "/%s", name);
}

/* Tape names stay inside the tape directory. */
static bool valid_tape_name(const char *name)
{
    if (!*name) return false;
    for (const char *p = name; *p; p++)
        if (*p == '/' || *p == '\\' || *p == ':') return false;
    return true;
}

/* One line of a .MAP file -> range, AUTO flag, or ENTRY address.
 * Accepts "AUTO", "XXXX.YYYY", or "XXXX-YYYY" (any case, 1-4 hex digits,
 * optional trailing "AUTO" on the same line, surrounding blanks, trailing ';' comment,
 * and "ENTRY hhhh" / "ENTRY=hhhh" metadata. */
static bool parse_map_line(const char *s, const char *e, range_t *r, bool *is_auto, int32_t *entry)
{
    while (s < e && (*s == ' ' || *s == '\t')) s++;
    if (s >= e || *s == ';') return false;

    /* ENTRY is display-only metadata; it never causes an automatic jump. */
    if ((e - s) >= 5 && !strncasecmp(s, "ENTRY", 5)) {
        const char *p = s + 5;
        while (p < e && (*p == ' ' || *p == '\t' || *p == '=')) p++;
        unsigned v = 0, n = 0;
        int d;
        while (p < e && (d = hexval(*p)) >= 0) { v = (v << 4) | (unsigned)d; p++; n++; }
        while (p < e && (*p == ' ' || *p == '\t')) p++;
        if (n >= 1 && n <= 4 && (p >= e || *p == ';')) *entry = (int32_t)v;
        return false;
    }

    /* Check for standalone "AUTO" directive line */
    if ((e - s) >= 4 && !strncasecmp(s, "AUTO", 4)) {
        const char *p = s + 4;
        while (p < e && (*p == ' ' || *p == '\t')) p++;
        if (p >= e || *p == ';') {
            *is_auto = true;
            return false;   /* flag parsed, no address range on this line */
        }
    }

    int d;
    unsigned v = 0, n = 0;
    while (s < e && (d = hexval(*s)) >= 0) { v = (v << 4) | (unsigned)d; s++; n++; }
    if (n < 1 || n > 4 || s >= e || (*s != '.' && *s != '-')) return false;
    r->start = (uint16_t)v;
    s++;

    v = 0; n = 0;
    while (s < e && (d = hexval(*s)) >= 0) { v = (v << 4) | (unsigned)d; s++; n++; }
    if (n < 1 || n > 4) return false;
    r->end = (uint16_t)v;

    while (s < e && (*s == ' ' || *s == '\t')) s++;

    /* Also allow inline "XXXX.YYYY AUTO" */
    if ((e - s) >= 4 && !strncasecmp(s, "AUTO", 4)) {
        s += 4;
        while (s < e && (*s == ' ' || *s == '\t')) s++;
        if (s >= e || *s == ';') {
            *is_auto = true;
            return r->end >= r->start;
        }
        return false;
    }

    if (s < e && *s != ';') return false;
    return r->end >= r->start;
}

/* Write the .MAP file for a tape file just saved. Returns an error word or NULL. */
static const char *write_map(const char *name, const range_t *rg, unsigned nr, bool autoload, int32_t entry)
{
    unsigned len = 0;
    if (autoload) {
        len += (unsigned)snprintf(mapbuf + len, sizeof mapbuf - len, "AUTO\r\n");
    }
    if (entry >= 0) {
        len += (unsigned)snprintf(mapbuf + len, sizeof mapbuf - len, "ENTRY %04X\r\n", (unsigned)entry);
    }
    for (unsigned i = 0; i < nr; i++)
        len += (unsigned)snprintf(mapbuf + len, sizeof mapbuf - len, "%04X.%04X\r\n",
                                  (unsigned)rg[i].start, (unsigned)rg[i].end);

    map_name(name, mapname, sizeof mapname);
    tape_path(mappath, sizeof mappath, mapname);
    if (f_open(&fil, mappath, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return "MAP";
    UINT done = 0;
    FRESULT fr = f_write(&fil, mapbuf, len, &done);
    FRESULT fc = f_close(&fil);
    return (fr != FR_OK || fc != FR_OK || done != len) ? "MAP" : NULL;
}

/* Read the .MAP that belongs to tape file 'name' into maprg[], map_auto and map_entry.
 * Returns the number of ranges found, or -1 if there is no readable .MAP. */
static int read_map(const char *name)
{
    map_auto = false;
    map_entry = -1;
    map_name(name, mapname, sizeof mapname);
    tape_path(mappath, sizeof mappath, mapname);
    if (f_open(&fil, mappath, FA_READ) != FR_OK) return -1;
    UINT got = 0;
    FRESULT fr = f_read(&fil, mapbuf, sizeof mapbuf - 1, &got);
    f_close(&fil);
    if (fr != FR_OK) return -1;
    mapbuf[got] = '\0';

    /* If the buffer filled up, drop the last (possibly cut-off) line. */
    char *end = mapbuf + got;
    if (got == sizeof mapbuf - 1) {
        while (end > mapbuf && end[-1] != '\n' && end[-1] != '\r') end--;
        *end = '\0';
    }

    const char *q = mapbuf;
    if ((uint8_t)q[0] == 0xEF && (uint8_t)q[1] == 0xBB && (uint8_t)q[2] == 0xBF) q += 3;  /* UTF-8 BOM */

    unsigned n = 0;
    while (*q) {
        const char *e = q;
        while (*e && *e != '\r' && *e != '\n') e++;
        range_t parsed;
        if (parse_map_line(q, e, &parsed, &map_auto, &map_entry) && n < ACI_MAX_RANGES)
            maprg[n++] = parsed;
        q = e;
        while (*q == '\r' || *q == '\n') q++;
    }
    return (int)n;
}

/* ---- commands ------------------------------------------------------------- */

static void help(const aci_host_t *h)
{
    say(h, "100.200W FILE.DAT [AUTO] [ENTRY addr]\r"
           "  AUTO=BOOT; ENTRY=DISPLAY-ONLY\r"
           "100.200R FILE.DAT           READ FROM SD\r"
           "100.200W                    WRITE TO CASSETTE (GP0)\r"
           "100.200R                    READ FROM CASSETTE (GP26)\r"
           "R [FILE.DAT]                READ SD USING .MAP\r"
           "L                           LIST SD TAPES\r"
           "M OLD.DAT NEW.DAT           RENAME SD TAPE AND .MAP\r"
           "D FILE.DAT                  DELETE SD TAPE AND .MAP\r"
           "?                           HELP\r"
           "(BLANK LINE)                BACK TO WOZMON\r");
}

/* Rename or delete a tape image and its companion .MAP file. A missing .MAP
 * is allowed so manually copied binary files can still be managed. */
static const char *rename_tape(const char *old_name, const char *new_name)
{
    if (!valid_tape_name(old_name) || !valid_tape_name(new_name) ||
        is_map_name(old_name) || is_map_name(new_name) ||
        !strcasecmp(old_name, new_name)) return "NAME";

    char old_path[sizeof path], new_path[sizeof path];
    char old_map[sizeof mapname], new_map[sizeof mapname];
    char old_map_path[sizeof mappath], new_map_path[sizeof mappath];
    FILINFO info;
    tape_path(old_path, sizeof old_path, old_name);
    tape_path(new_path, sizeof new_path, new_name);
    map_name(old_name, old_map, sizeof old_map);
    map_name(new_name, new_map, sizeof new_map);
    tape_path(old_map_path, sizeof old_map_path, old_map);
    tape_path(new_map_path, sizeof new_map_path, new_map);

    if (f_stat(old_path, &info) != FR_OK) return "NOT FOUND";
    if (f_stat(new_path, &info) == FR_OK) return "EXISTS";
    bool same_map = !strcasecmp(old_map, new_map);
    bool have_old_map = f_stat(old_map_path, &info) == FR_OK;
    if (!same_map && f_stat(new_map_path, &info) == FR_OK) return "EXISTS";

    FRESULT fr = f_rename(old_path, new_path);
    if (fr != FR_OK) return "RENAME";

    if (have_old_map && !same_map) {
        fr = f_rename(old_map_path, new_map_path);
        if (fr != FR_OK) {
            (void)f_rename(new_path, old_path); /* best-effort rollback */
            return "MAP";
        }
    }
    return NULL;
}

static const char *delete_tape(const char *name)
{
    if (!valid_tape_name(name) || is_map_name(name)) return "NAME";

    char file_path[sizeof path];
    char map[sizeof mapname], map_path[sizeof mappath];
    FILINFO info;
    tape_path(file_path, sizeof file_path, name);
    map_name(name, map, sizeof map);
    tape_path(map_path, sizeof map_path, map);

    if (f_stat(file_path, &info) != FR_OK) return "NOT FOUND";
    FRESULT fr = f_unlink(file_path);
    if (fr != FR_OK) return "DELETE";
    FRESULT map_fr = f_stat(map_path, &info);
    if (map_fr == FR_OK && f_unlink(map_path) != FR_OK) return "MAP";
    if (map_fr != FR_OK && map_fr != FR_NO_FILE && map_fr != FR_NO_PATH) return "MAP";
    return NULL;
}

/* L / DIR: list tape files that have a .MAP file, with the ranges they came from. */
static void list_files(const aci_host_t *h)
{
    if (f_mount(&fs, "0:", 1) != FR_OK) { fail(h, "NO SD"); return; }
    FRESULT dr = f_opendir(&dir, ACI_TAPE_DIR);
    if (dr != FR_OK) {
        f_mount(NULL, "0:", 0);
        if (dr == FR_NO_PATH || dr == FR_NO_FILE) say(h, "NO FILES\r");   /* no tape directory yet */
        else                                       fail(h, "DIR");
        return;
    }

    unsigned files = 0;
    static char out[sizeof fno.fname + 48];       /* room for the longest name + size text */
    for (;;) {
        if (f_readdir(&dir, &fno) != FR_OK || fno.fname[0] == '\0') break;
        if (fno.fattrib & (AM_HID | AM_SYS | AM_DIR)) continue;
        if (is_map_name(fno.fname)) continue;                 /* the range files themselves */

        int n = read_map(fno.fname);
        if (n < 0) continue;                                  /* no .MAP: not listed */

        snprintf(out, sizeof out, "%-12s %lu ($%04lX)%s%s\r", fno.fname,
                 (unsigned long)fno.fsize, (unsigned long)fno.fsize,
                 map_auto ? " [AUTO]" : "",
                 map_entry >= 0 ? " [ENTRY]" : "");
        say(h, out);
        files++;

        if (map_entry >= 0) {
            snprintf(out, sizeof out, "  ENTRY %04X\r", (unsigned)map_entry);
            say(h, out);
        }

        if (n == 0) { say(h, "  NO RANGES\r"); continue; }

        /* the ranges, normalised, four per line, indented */
        for (int i = 0; i < n; i++) {
            char tok[16];
            snprintf(tok, sizeof tok, "%04X.%04X", (unsigned)maprg[i].start, (unsigned)maprg[i].end);
            if (i % 4 == 0) say(h, "  ");
            say(h, tok);
            h->put_char((i % 4 == 3 || i == n - 1) ? '\r' : ' ');
        }
    }
    f_closedir(&dir);
    f_mount(NULL, "0:", 0);

    if (!files) say(h, "NO FILES\r");
    else { snprintf(out, sizeof out, "%u FILE%s\r", files, files == 1 ? "" : "S"); say(h, out); }
}

/* Execute the line the ACI ROM left in the monitor buffer ($0200). */
bool aci_execute(const aci_host_t *h)
{
    /* Copy the typed line out of the monitor buffer (characters have bit 7 set). */
    unsigned len = 0;
    for (unsigned i = 0; i < 128; i++) {
        uint8_t c = h->read((uint16_t)(0x200 + i)) & 0x7F;
        if (c == '\r') break;
        if (len < ACI_LINE_MAX) line[len++] = (char)c;
    }
    line[len] = '\0';

    /* Tokenise on spaces: range tokens and up to four command words. */
    range_t rg[ACI_MAX_RANGES];
    unsigned nr = 0, nw = 0;
    char op = 0;
    const char *words[4];
    bool any = false;

    char *p = line;
    while (*p) {
        while (*p == ' ') p++;
        if (!*p) break;
        char *tok = p;
        while (*p && *p != ' ') p++;
        if (*p) *p++ = '\0';
        any = true;

        range_t r; char o;
        if (parse_range(tok, &r, &o)) {
            if (nw || nr == ACI_MAX_RANGES || (nr && o != op)) { fail(h, "SYNTAX"); return false; }
            if (r.end < r.start) { fail(h, "RANGE"); return false; }
            rg[nr++] = r;
            op = o;
        } else {
            if (nw == 4u) { fail(h, "SYNTAX"); return false; }   /* save options may include ENTRY and its address */
            words[nw++] = tok;
        }
    }
    if (!any) return false;                            /* blank-ish line: nothing to do */
    /* If ranges were given WITHOUT a filename, use the physical cassette audio routines */
    if (nr > 0 && nw == 0) {
        const char *err = (op == 'W') ? tape_audio_write(h, rg, nr)
                                      : tape_audio_read(h, rg, nr);
        if (err) fail(h, err);
        else     { say(h, "OK"); h->put_char('\r'); }
        return true;
    }

    /* Decide what was asked for on the SD card. */
    const char *name;
    bool from_map = false;
    bool autoload = false;
    int32_t entry = -1;
    if (nr == 0) {
        if (nw == 1 && !strcmp(words[0], "?")) { help(h); return false; }
        if (nw == 1 && (!strcasecmp(words[0], "L") || !strcasecmp(words[0], "DIR"))) { list_files(h); return false; }
        if (nw == 2 && !strcasecmp(words[0], "D")) {
            if (!valid_tape_name(words[1]) || is_map_name(words[1])) { fail(h, "NAME"); return false; }
            if (f_mount(&fs, "0:", 1) != FR_OK) { fail(h, "NO SD"); return false; }
            const char *err = delete_tape(words[1]);
            f_mount(NULL, "0:", 0);
            if (err) fail(h, err); else { say(h, "OK"); h->put_char('\r'); }
            return false;
        }
        if (nw == 3 && !strcasecmp(words[0], "M")) {
            if (!valid_tape_name(words[1]) || !valid_tape_name(words[2]) ||
                is_map_name(words[1]) || is_map_name(words[2])) { fail(h, "NAME"); return false; }
            if (f_mount(&fs, "0:", 1) != FR_OK) { fail(h, "NO SD"); return false; }
            const char *err = rename_tape(words[1], words[2]);
            f_mount(NULL, "0:", 0);
            if (err) fail(h, err); else { say(h, "OK"); h->put_char('\r'); }
            return false;
        }
        if (!strcasecmp(words[0], "R")) {              /* R [FILE]: ranges come from FILE.MAP */
            from_map = true;
            op = 'R';
            name = (nw == 2) ? words[1] : ACI_DEFAULT_NAME;
        } else {
            fail(h, "SYNTAX");
            return false;
        }
    } else {
        name = words[0];
        for (unsigned i = 1; i < nw; i++) {
            if (op == 'W' && !autoload && !strcasecmp(words[i], "AUTO")) {
                autoload = true;
            } else if (op == 'W' && entry < 0 && !strcasecmp(words[i], "ENTRY") &&
                       i + 1 < nw && parse_addr(words[i + 1], &entry)) {
                i++; /* consume the ENTRY address */
            } else {
                fail(h, "SYNTAX");
                return false;
            }
        }
    }

    /* Filename-based and map-based SD operations stay at the ACI prompt.
     * The only commands that leave it are the physical no-filename W/R
     * transfers handled above. */
    bool leave_aci = false;
    if (!valid_tape_name(name)) { fail(h, "NAME"); return leave_aci; }

    const char *err = NULL;

    if (f_mount(&fs, "0:", 1) != FR_OK) { fail(h, "NO SD"); return leave_aci; }

    if (from_map) {
        int n = read_map(name);
        if (n < 0)       err = "NO MAP";
        else if (n == 0) err = "NO RANGES";
        else { nr = (unsigned)n; memcpy(rg, maprg, nr * sizeof rg[0]); }
    } else if (op == 'W') {
        if (is_map_name(name)) {                       /* would collide with its own range file */
            err = "NAME";
        } else {
            map_name(name, mapname, sizeof mapname);
            tape_path(mappath, sizeof mappath, mapname);
            f_unlink(mappath);                         /* old range info is now stale */
            f_mkdir(APPLE1_ROOT);                      /* first save: create the root folder first ... */
            f_mkdir(ACI_TAPE_DIR);                     /* ... then the tape folder inside it (f_mkdir is not recursive) */
        }
    }

    if (!err) {
        tape_path(path, sizeof path, name);
        FRESULT fr = f_open(&fil, path, op == 'W' ? (FA_WRITE | FA_CREATE_ALWAYS) : FA_READ);
        if (fr != FR_OK) {
            err = (op == 'W') ? "CREATE" : "NOT FOUND";
        } else {
            for (unsigned i = 0; i < nr && !err; i++) {
                uint32_t a = rg[i].start;
                uint32_t left = (uint32_t)rg[i].end - rg[i].start + 1;
                while (left && !err) {
                    UINT n = left > sizeof buf ? (UINT)sizeof buf : (UINT)left;
                    UINT done = 0;
                    if (op == 'W') {
                        for (UINT k = 0; k < n; k++) buf[k] = h->read((uint16_t)(a + k));
                        fr = f_write(&fil, buf, n, &done);
                        if (fr != FR_OK || done != n) err = "WRITE";
                    } else {
                        fr = f_read(&fil, buf, n, &done);
                        for (UINT k = 0; k < done; k++) h->write((uint16_t)(a + k), buf[k]);
                        if (fr != FR_OK) err = "READ";
                        else if (done != n) err = "EOF";
                    }
                    a += n;
                    left -= n;
                }
            }
            if (f_close(&fil) != FR_OK && !err) err = "CLOSE";
            if (op == 'W' && !err) err = write_map(name, rg, nr, autoload, entry); /* ranges and optional metadata */
        }
    }
    f_mount(NULL, "0:", 0);                            /* unmount: card can be swapped */

    if (err) fail(h, err);
    else     { say(h, "OK"); h->put_char('\r'); }
    return leave_aci;
}

/* ---- Boot-time autoloading from <APPLE1_ROOT>/tape ------------------------- */

/* Scan <APPLE1_ROOT>/tape for tape files whose .MAP has the AUTO flag set and
 * load them via host->autoload_write. AUTO images may replace ROM pages.
 * Returns number of images loaded, or -1 if no SD card. */
int aci_autoload(const aci_host_t *h)
{
    if (f_mount(&fs, "0:", 1) != FR_OK) return -1;

    FRESULT dr = f_opendir(&dir, ACI_TAPE_DIR);
    if (dr != FR_OK) {
        f_mount(NULL, "0:", 0);
        return 0;
    }

    int loaded = 0;
    for (;;) {
        if (f_readdir(&dir, &fno) != FR_OK || fno.fname[0] == '\0') break;
        if (fno.fattrib & (AM_HID | AM_SYS | AM_DIR)) continue;
        if (is_map_name(fno.fname)) continue;

        int nr = read_map(fno.fname);
        if (nr <= 0 || !map_auto) continue;

        tape_path(path, sizeof path, fno.fname);
        if (f_open(&fil, path, FA_READ) != FR_OK) continue;

        bool ok = true;
        for (int i = 0; i < nr && ok; i++) {
            uint32_t a = maprg[i].start;
            uint32_t left = (uint32_t)maprg[i].end - maprg[i].start + 1;
            while (left && ok) {
                UINT n = left > sizeof buf ? (UINT)sizeof buf : (UINT)left;
                UINT done = 0;
                FRESULT fr = f_read(&fil, buf, n, &done);
                for (UINT k = 0; k < done; k++) h->autoload_write((uint16_t)(a + k), buf[k]);
                if (fr != FR_OK || done != n) ok = false;
                a += n;
                left -= n;
            }
        }
        f_close(&fil);

        if (ok) {
            char msg[sizeof fno.fname + 40];
            snprintf(msg, sizeof msg, "AUTOLOAD: %s (%04X.%04X%s)\r\n",
                     fno.fname, (unsigned)maprg[0].start, (unsigned)maprg[nr - 1].end,
                     nr > 1 ? "..." : "");
            say(h, msg);
            loaded++;
        }
    }

    f_closedir(&dir);
    f_mount(NULL, "0:", 0);
    return loaded;
}
