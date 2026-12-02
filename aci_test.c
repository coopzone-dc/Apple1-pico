/*
 * aci_test.c - cassette level-setting test.      Z = write the test tape,   X = read it back.
 *
 * Purpose: record Z on a cassette, rewind, then run X while the tape plays. X shows, while you turn the
 * deck's volume, how far the weakest half-cycles swing past the decoder's decision threshold at the
 * Pico's ADC (GP26), and counts decoding errors. X also works as a plain level meter on any tape that
 * has a 1 kHz leader tone. X uses the same decision rule as the normal R command, so a volume where X
 * reads the test tape cleanly is one where R will read your programs.
 *
 * The signal is the same as a normal tape (see aci.c): 1 kHz leader, a sync pulse, then bits as
 * 1000 Hz cycles ('1') and 2000 Hz cycles ('0'). The test tape is:
 *
 *     leader 10 s | sync | block 0 | tone 0.3 s | sync | block 1 | ... | block 43 | stop cycle
 *
 * Each block is 512 bytes of the counting pattern 0,1,2..255,0,1..255 (every bit combination).
 * Total: 22,528 bytes, about 2 min 38 s.
 *
 * WHY THE TONE BETWEEN BLOCKS: while a block is being decoded the reader must not do anything
 * else (printing even a short line would make it miss an edge). The 0.3 s tone is a safe place to
 * print a status line, and the sync pulse after it re-aligns the reader, so one damaged block
 * cannot upset the next ones.
 *
 * This file has its own copies of the edge-detection helpers (tt_*), so the production tape
 * read/write code in aci.c is untouched; the waveform and thresholds match it exactly.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "pico/stdlib.h"
#include "hardware/adc.h"
#include "aci.h"
#include "aci_tape.h"
#include "aci_test.h"

/* ---- test tape layout ----------------------------------------------------- */
#ifndef TT_BLOCKS
#define TT_BLOCKS          44          /* blocks on the tape                                  */
#endif
#ifndef TT_BLOCK_BYTES
#define TT_BLOCK_BYTES     512         /* bytes per block: counting pattern 0..255, twice     */
#endif
#ifndef TT_LEADER_CYCLES
#define TT_LEADER_CYCLES   10000       /* first leader: 10 s of 1 kHz, as on a normal tape    */
#endif
#ifndef TT_GAP_CYCLES
#define TT_GAP_CYCLES      300         /* tone between blocks: 0.3 s of 1 kHz                 */
#endif

/* ---- level measurement -----------------------------------------------------------------------
 * What matters to the decoder is how far each half-cycle swings PAST the decision threshold
 * (calibrated midpoint +/- TAPE_ADC_HYSTERESIS). We record that "swing" for every half-cycle the
 * decoder actually sees, and report the WEAKEST (the 3rd smallest, so one stray glitch does not count),
 * the TYPICAL (mean) and the share of half-cycles that touched the ADC limits. The weakest ones
 * are normally the 2 kHz bits and the sync pulse, because a cassette deck rolls off high frequencies.
 * Clipping at the ADC limits is reported but is NOT a problem for this decoder (a clipped square
 * wave decodes perfectly), so it never asks you to lower the volume by itself.
 * All values are ADC counts (0..4095 = 0..3.3 V). */
#ifndef TT_WEAK_LOW
#define TT_WEAK_LOW   (TAPE_ADC_HYSTERESIS + 25)  /* < 25 counts of margin over the detection threshold: edges will be missed */
#endif
#ifndef TT_WEAK_MARG
#define TT_WEAK_MARG  (TAPE_ADC_HYSTERESIS + 65)  /* < 65 counts of margin: it works, but with little to spare */
#endif
#define TT_CLIP_LO    20                          /* a sample at/below this ...                             */
#define TT_CLIP_HI    4075                        /* ... or at/above this counts as touching the ADC limit  */

#define TT_WAIT_TIMEOUT_US 300000000ULL   /* give up waiting for the tape after 5 minutes     */
#define TT_BLOCK_GAP_US    5000000ULL     /* max wait for the tone + sync between blocks      */

/* ---- output helpers ------------------------------------------------------- */
static void tt_say(const aci_host_t *h, const char *s) { while (*s) h->put_char(*s++); }
static void tt_flush(const aci_host_t *h)              { if (h->flush) h->flush(); }
static bool tt_abort(const aci_host_t *h)              { return h->key_pressed && h->key_pressed(); }

/* One display line (the Apple-1 screen is 40 columns: keep lines under 40 characters). */
#define TT_LINE(h, ...) do { char b_[48]; snprintf(b_, sizeof b_, __VA_ARGS__); \
                             tt_say((h), b_); (h)->put_char('\r'); tt_flush(h); } while (0)

/* =========================================================================== */
/* Z: write the test tape                                                       */
/* =========================================================================== */
static inline void tt_led(void)
{
#ifdef PICO_DEFAULT_LED_PIN
    gpio_xor_mask(1u << PICO_DEFAULT_LED_PIN);
#endif
}

/* One full cycle: high half then low half (identical to aci.c's tape_write_cycle) */
static inline void tt_cycle(uint32_t half_us)
{
    gpio_put(TAPE_OUT_PIN, 1);
    sleep_us(half_us);
    gpio_put(TAPE_OUT_PIN, 0);
    sleep_us(half_us);
}

/* Sync pulse: 250 us high + 500 us low (identical to aci.c) */
static void tt_sync(void)
{
    gpio_put(TAPE_OUT_PIN, 1);
    sleep_us(250);
    gpio_put(TAPE_OUT_PIN, 0);
    sleep_us(500);
}

/* One block of the counting pattern, MSB first. Returns false if the user pressed a key. */
static bool tt_send_block(const aci_host_t *h)
{
    for (unsigned k = 0; k < TT_BLOCK_BYTES; k++) {
        if ((k & 3u) == 0u) tt_led();
        if ((k & 127u) == 127u && tt_abort(h)) return false;     /* a few us, far inside the 250 us margin */
        uint8_t byte = (uint8_t)k;
        for (int bit = 7; bit >= 0; bit--)
            tt_cycle(((byte >> bit) & 1) ? 500 : 250);
    }
    return true;
}

const char *aci_tape_test_write(const aci_host_t *h)
{
    TT_LINE(h, "CASSETTE WRITE TEST, ABOUT 2:40");
    TT_LINE(h, "START RECORDING NOW. ANY KEY STOPS");

    gpio_init(TAPE_OUT_PIN);
    gpio_set_dir(TAPE_OUT_PIN, GPIO_OUT);
    gpio_put(TAPE_OUT_PIN, 0);

    for (unsigned i = 0; i < TT_LEADER_CYCLES; i++) {            /* 10 s leader */
        tt_cycle(500);
        if ((i % 1000u) == 999u && tt_abort(h)) goto aborted;
    }
    tt_sync();

    for (unsigned blk = 0; blk < TT_BLOCKS; blk++) {
        if (!tt_send_block(h)) goto aborted;
        if (blk + 1 < TT_BLOCKS) {
            for (unsigned i = 0; i < TT_GAP_CYCLES; i++) tt_cycle(500);   /* tone: reader prints here */
            tt_sync();
        }
    }
    tt_cycle(250);                          /* stop cycle: gives the last bit a clean rising edge */
    gpio_put(TAPE_OUT_PIN, 0);
    TT_LINE(h, "TEST TAPE WRITTEN, %u BLOCKS", (unsigned)TT_BLOCKS);
    return NULL;

aborted:
    gpio_put(TAPE_OUT_PIN, 0);
    return "ABORTED";
}

/* =========================================================================== */
/* X: read the test tape and report the level                                    */
/* =========================================================================== */
static uint16_t lv_min, lv_max;          /* smallest / largest raw ADC value (only used when there are no edges at all) */

static inline uint16_t tt_sample(void)
{
    uint16_t s = adc_read();
    if (s < lv_min) lv_min = s;
    if (s > lv_max) lv_max = s;
    return s;
}
static void tt_lv_reset(void) { lv_min = 4095; lv_max = 0; }

/* ---- half-cycle statistics ---------------------------------------------------------------- */
typedef struct {
    unsigned n;            /* half-cycles measured                                   */
    unsigned clipped;      /* ... of which touched the ADC limit                     */
    uint32_t sum;          /* sum of swings                                          */
    uint16_t weak[3];      /* the three smallest swings, ascending                   */
} tt_stats_t;

static tt_stats_t st_win, st_all;       /* current window (second / block) and the whole run */
static int  hc_peak;                    /* largest swing past the midpoint in the half-cycle in progress */
static bool hc_clip;                    /* ... and whether it touched the ADC limit */
static bool hc_skip;                    /* the next half-cycle to end is a partial one: ignore it */
static bool hc_tone;                    /* waiting/locking on the 1 kHz tone: only tone-length half-cycles count */

static void tt_stats_clear(tt_stats_t *s) { memset(s, 0, sizeof *s); s->weak[0] = s->weak[1] = s->weak[2] = 0xFFFF; }
static void tt_stats_add(tt_stats_t *s, unsigned swing, bool clip)
{
    s->n++; s->sum += swing; if (clip) s->clipped++;
    if (swing < s->weak[2]) {
        s->weak[2] = (uint16_t)swing;
        if (s->weak[2] < s->weak[1]) { uint16_t t = s->weak[1]; s->weak[1] = s->weak[2]; s->weak[2] = t; }
        if (s->weak[1] < s->weak[0]) { uint16_t t = s->weak[0]; s->weak[0] = s->weak[1]; s->weak[1] = t; }
    }
}
static unsigned tt_weak(const tt_stats_t *s)  { return s->n >= 3 ? s->weak[2] : s->n ? s->weak[s->n - 1] : 0; }
static unsigned tt_typ(const tt_stats_t *s)   { return s->n ? s->sum / s->n : 0; }
static unsigned tt_clip_pct(const tt_stats_t *s) { return s->n ? s->clipped * 100u / s->n : 0; }
static unsigned tt_pct_max(unsigned swing)       { unsigned p = swing * 100u / 2047u; return p > 100u ? 100u : p; }   /* 2047 = largest possible swing */
static void tt_stats_reset_all(void) { tt_stats_clear(&st_win); tt_stats_clear(&st_all); hc_peak = 0; hc_clip = false; hc_skip = true; hc_tone = true; }

/* called for every ADC sample while a half-cycle is in progress */
static inline void tt_track(uint16_t s, bool state, uint16_t mid)
{
    int e = state ? (int)s - (int)mid : (int)mid - (int)s;
    if (e > hc_peak) hc_peak = e;
    if (state ? (s >= TT_CLIP_HI) : (s <= TT_CLIP_LO)) hc_clip = true;
}
/* Called when a half-cycle of length dt (us) has just ended at a threshold crossing.
 * While waiting for / locking on the 1 kHz leader (hc_tone), only half-cycles of tone length (375..750 us,
 * the same window the lock rule uses) count towards the level; anything else (hiss, hum, the tape-start thump)
 * is not the signal we are setting the volume for, and it also breaks the streak, so the window always holds
 * just the current run of tone half-cycles. */
static inline void tt_close(uint32_t dt)
{
    if (hc_skip) hc_skip = false;
    else if (hc_tone && !(dt > 375 && dt < 750)) tt_stats_clear(&st_win);
    else { tt_stats_add(&st_win, (unsigned)hc_peak, hc_clip); tt_stats_add(&st_all, (unsigned)hc_peak, hc_clip); }
    hc_peak = 0; hc_clip = false;
}

/* ---- copies of aci.c's helpers, with level tracking ---------------------------------------- */
static uint16_t tt_calibrate(void)
{
    uint32_t min_v = 4095, max_v = 0, sum = 0;
    const unsigned samples = 400;
    for (unsigned i = 0; i < samples; i++) {
        uint16_t s = tt_sample();
        if (s < min_v) min_v = s;
        if (s > max_v) max_v = s;
        sum += s;
        sleep_us(50);
    }
    if ((max_v - min_v) > 150) return (uint16_t)((min_v + max_v) / 2);
    return (uint16_t)(sum / samples);
}

static uint32_t tt_wait_rising_edge(bool *state, uint16_t mid, uint64_t deadline_us)
{
    uint64_t t0 = time_us_64();
    uint16_t low_thresh  = (mid > TAPE_ADC_HYSTERESIS) ? (mid - TAPE_ADC_HYSTERESIS) : 0;
    uint16_t high_thresh = mid + TAPE_ADC_HYSTERESIS;
    while (*state) {
        if (time_us_64() >= deadline_us) return 0;
        uint16_t s = tt_sample(); tt_track(s, true, mid);
        if (s < low_thresh) { *state = false; tt_close(0); tt_track(s, false, mid); }
    }
    while (!*state) {
        if (time_us_64() >= deadline_us) return 0;
        uint16_t s = tt_sample(); tt_track(s, false, mid);
        if (s > high_thresh) { *state = true; tt_close(0); tt_track(s, true, mid); return (uint32_t)(time_us_64() - t0); }
    }
    return 0;
}

static uint32_t tt_wait_half_cycle(bool *state, uint16_t mid, uint64_t deadline_us)
{
    uint64_t t0 = time_us_64();
    uint16_t low_thresh  = (mid > TAPE_ADC_HYSTERESIS) ? (mid - TAPE_ADC_HYSTERESIS) : 0;
    uint16_t high_thresh = mid + TAPE_ADC_HYSTERESIS;
    while (time_us_64() < deadline_us) {
        uint16_t s = tt_sample(); tt_track(s, *state, mid);
        if (*state && s < low_thresh)        { uint32_t dt = (uint32_t)(time_us_64() - t0); *state = false; tt_close(dt); tt_track(s, false, mid); return dt; }
        else if (!*state && s > high_thresh) { uint32_t dt = (uint32_t)(time_us_64() - t0); *state = true;  tt_close(dt); tt_track(s, true, mid);  return dt; }
    }
    return 0;
}

/* After doing something slow (printing) we are in the middle of a half-cycle: take a fresh state and
 * throw away two partial measurements so the next one starts exactly on an edge. */
static void tt_resync(bool *state, uint16_t mid)
{
    *state = (tt_sample() > mid);
    hc_skip = true; hc_peak = 0; hc_clip = false;
    (void)tt_wait_half_cycle(state, mid, time_us_64() + 1000000ULL);
    (void)tt_wait_half_cycle(state, mid, time_us_64() + 1000000ULL);
}

/* ---- verdict & display ------------------------------------------------------------------- */
typedef enum { V_NONE, V_LOW, V_MARG, V_OK } tt_v_t;
static tt_v_t tt_verdict(const tt_stats_t *s)
{
    if (s->n < 3)                    return V_NONE;
    if (tt_weak(s) < TT_WEAK_LOW)    return V_LOW;
    if (tt_weak(s) < TT_WEAK_MARG)   return V_MARG;
    return V_OK;
}
static const char *tt_vshort(tt_v_t v) { return v == V_OK ? "OK" : v == V_MARG ? "MARG" : v == V_LOW ? "LOW" : "NONE"; }
static const char *tt_vlong(tt_v_t v)  { return v == V_OK ? "OK" : v == V_MARG ? "MARGINAL" : v == V_LOW ? "LOW" : "NO SIGNAL"; }

/* live meter line */
static void tt_meter(const aci_host_t *h, const char *tag)
{
    if (st_win.n < 3) {
        unsigned pp = lv_max >= lv_min ? (unsigned)(lv_max - lv_min) : 0u;
        TT_LINE(h, "%s NO TONE PP %04u", tag, pp);           /* nothing that looks like the 1 kHz leader yet; PP = raw noise/signal size */
        return;
    }
    TT_LINE(h, "%s WK%04u TY%04u C%2u%% %s", tag, tt_weak(&st_win), tt_typ(&st_win), tt_clip_pct(&st_win), tt_vshort(tt_verdict(&st_win)));
}

typedef enum { TT_DONE, TT_LOST, TT_STOPPED } tt_end_t;

const char *aci_tape_test_read(const aci_host_t *h)
{
    adc_init();
    adc_gpio_init(TAPE_IN_PIN);
    adc_select_input(TAPE_IN_ADC_CHAN);

    TT_LINE(h, "CASSETTE READ TEST. PLAY THE TAPE.");
    TT_LINE(h, "SET THE VOLUME. ANY KEY STOPS.");

    tt_lv_reset();
    tt_stats_reset_all();
    uint16_t mid  = tt_calibrate();
    bool     state = (tt_sample() > mid);

    /* ---- 1. live level meter once a second until the 1 kHz leader locks ------ */
    uint64_t give_up  = time_us_64() + TT_WAIT_TIMEOUT_US;
    uint64_t next_rep = time_us_64() + 1000000ULL;
    unsigned good = 0;
    for (;;) {
        uint32_t dt  = tt_wait_half_cycle(&state, mid, next_rep);
        uint64_t now = time_us_64();
        if (dt > 375 && dt < 750) good++; else good = 0;          /* same lock rule as aci.c */
        if (good >= 100) break;
        if (now >= next_rep) {
            tt_meter(h, "WAIT");
            if (tt_abort(h))      return "ABORTED";
            if (now >= give_up)   return "TIMEOUT";
            tt_lv_reset();
            tt_stats_clear(&st_win);
            state = (tt_sample() > mid);
            hc_skip = true; hc_peak = 0; hc_clip = false;
            good = 0;
            next_rep = time_us_64() + 1000000ULL;
        }
    }
    tt_meter(h, "LOCK");                                          /* swing of the locked leader */
    tt_resync(&state, mid);
    tt_stats_clear(&st_all);                                      /* the run's statistics start here */

    /* ---- 2. sync pulse (first half-cycle < 375 us after the leader), as in aci.c ----- */
    uint64_t deadline = time_us_64() + 15000000ULL;
    for (;;) {
        uint32_t dt = tt_wait_half_cycle(&state, mid, deadline);
        if (dt == 0) { TT_LINE(h, "SYNC PULSE NOT FOUND"); TT_LINE(h, "TRY MORE VOLUME (SYNC IS WEAKEST)"); return "TIMEOUT"; }
        if (dt < 375) {
            if (tt_wait_rising_edge(&state, mid, deadline) == 0) { TT_LINE(h, "SYNC PULSE NOT FOUND"); return "TIMEOUT"; }
            break;
        }
    }

    /* ---- 3. the blocks --------------------------------------------------------- */
    unsigned total_err = 0, bytes_done = 0;
    tt_end_t end = TT_DONE;

    for (unsigned blk = 0; blk < TT_BLOCKS; blk++) {
        tt_lv_reset();
        tt_stats_clear(&st_win);
        hc_tone = false;                                          /* data: every half-cycle counts */
        unsigned errs = 0, k;
        bool lost = false;
        for (k = 0; k < TT_BLOCK_BYTES && !lost; k++) {
            uint8_t byte = 0;
            deadline = time_us_64() + 2000000ULL;
            for (int bit = 7; bit >= 0; bit--) {
                uint32_t period = tt_wait_rising_edge(&state, mid, deadline);
                if (period == 0) { lost = true; break; }          /* no edge for 2 s: the signal is gone */
                if (period > 750) byte |= (uint8_t)(1u << bit);   /* ~1000 us = '1', ~500 us = '0' */
            }
            if (lost) break;
            if (byte != (uint8_t)k) errs++;
        }
        total_err  += errs;
        bytes_done += k;
        if (lost) { TT_LINE(h, "SIGNAL LOST IN BLOCK %02u", blk + 1); end = TT_LOST; break; }

        tt_stats_t bs = st_win;                                   /* this block's swing statistics */
        hc_tone = true;                                           /* the tone between blocks follows */
        #define TT_BLK_LINE() TT_LINE(h, "B%02u E%04u WK%04u TY%04u C%2u%% %s", blk + 1, total_err, \
                                      tt_weak(&bs), tt_typ(&bs), tt_clip_pct(&bs), tt_vshort(tt_verdict(&bs)))
        if (blk + 1 == TT_BLOCKS) { TT_BLK_LINE(); break; }       /* last block: no tone after it */

        /* tone between blocks: lock onto it, print the status line, then wait for the next sync */
        unsigned g = 0;
        deadline = time_us_64() + TT_BLOCK_GAP_US;
        while (g < 100) {
            uint32_t dt = tt_wait_half_cycle(&state, mid, deadline);
            if (dt == 0) { TT_LINE(h, "NO TONE AFTER BLOCK %02u", blk + 1); end = TT_LOST; break; }
            if (dt > 375 && dt < 750) g++; else g = 0;
        }
        if (end == TT_LOST) break;
        TT_BLK_LINE();
        if (tt_abort(h)) { end = TT_STOPPED; break; }
        tt_resync(&state, mid);
        deadline = time_us_64() + TT_BLOCK_GAP_US;
        for (;;) {
            uint32_t dt = tt_wait_half_cycle(&state, mid, deadline);
            if (dt == 0) { TT_LINE(h, "NO SYNC AFTER BLOCK %02u", blk + 1); end = TT_LOST; break; }
            if (dt < 375) {
                if (tt_wait_rising_edge(&state, mid, deadline) == 0) { end = TT_LOST; }
                break;
            }
        }
        if (end == TT_LOST) break;
    }

    /* ---- 4. summary ---------------------------------------------------------- */
    tt_v_t v = tt_verdict(&st_all);
    unsigned cp = tt_clip_pct(&st_all);
    TT_LINE(h, "%s: %u BYTES, %u BAD", end == TT_DONE ? "DONE" : end == TT_STOPPED ? "STOPPED" : "ENDED EARLY",
            bytes_done, total_err);
    TT_LINE(h, "WEAKEST SWING %04u = %u%% OF MAX", tt_weak(&st_all), tt_pct_max(tt_weak(&st_all)));
    TT_LINE(h, "TYPICAL SWING %04u = %u%% OF MAX", tt_typ(&st_all), tt_pct_max(tt_typ(&st_all)));
    TT_LINE(h, "CLIPPED HALF-CYCLES %u%%", cp);
    TT_LINE(h, "RESULT: %s", tt_vlong(v));
    if      (v == V_NONE)          TT_LINE(h, "CHECK CABLE, PLAY BUTTON, VOLUME");
    else if (v == V_LOW)           TT_LINE(h, "RAISE THE PLAYBACK VOLUME");
    else if (v == V_MARG)          TT_LINE(h, "RAISE THE VOLUME A LITTLE");
    else if (total_err && cp >= 25) TT_LINE(h, "ERRORS AND HEAVY CLIPPING: TRY LOWER");
    else if (total_err)            TT_LINE(h, "ERRORS AT GOOD LEVEL: RE-RECORD");
    else if (end == TT_DONE && cp >= 90) { TT_LINE(h, "SIGNAL SLAMS BOTH ADC LIMITS."); TT_LINE(h, "IT READS FINE, BUT LOWER IS SAFER"); }
    else if (end == TT_DONE && cp >= 25) TT_LINE(h, "HOT SIGNAL, BUT IT READS FINE");
    else if (end == TT_DONE)       TT_LINE(h, "TAPE LEVEL IS GOOD");

    return end == TT_DONE ? NULL : end == TT_STOPPED ? "ABORTED" : "SIGNAL LOST";
}
