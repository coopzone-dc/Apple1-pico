/* Host-side test of the cassette Z (write) and X (read) tests.
 *
 * Runs the REAL aci_test.c and the REAL production tape reader (aci.c) against a simulated tape:
 * a fake clock, the waveform that Z writes (recorded from the gpio_put calls) replayed through a fake
 * ADC with adjustable level / DC offset / noise, dropped pulses and signal dropouts.  Printing costs
 * time (a flush takes 5 ms here), so a design that printed while decoding a block would fail.
 */
#include <assert.h>
#include <math.h>
#include <stdlib.h>
#include "aci.c"          /* production code (tape_audio_read is static, so include, don't link) */
#include "aci_test.c"


/* ---- fake world ---------------------------------------------------------------------------- */
static uint64_t now_us;
typedef struct { uint64_t t; int v; } edge_t;
static edge_t *edges, *pbe;            /* recorded edges; edges as replayed (may be damaged) */
static size_t   n_edges, n_pbe, cap_edges;
static uint64_t wstart; static int recording;

static uint64_t hk_time(void)          { return now_us; }
static void     hk_sleep(uint64_t us)  { now_us += us; }
static void     hk_gpio_put(uint pin, int v)
{
    if (!recording || pin != TAPE_OUT_PIN) return;
    if (n_edges == 0 ? v == 0 : edges[n_edges - 1].v == v) return;           /* only changes (line starts low) */
    if (n_edges == cap_edges) { cap_edges = cap_edges ? cap_edges * 2 : 1 << 20; edges = realloc(edges, cap_edges * sizeof *edges); }
    edges[n_edges].t = now_us - wstart; edges[n_edges].v = v; n_edges++;
}

static double speed = 1.0;            /* tape speed error: 1.1 = plays 10 % fast */
static double fc_hz = 1e9, ylp;       /* deck roll-off (low-pass); 1e9 = ideal square wave */
static uint64_t last_us; static unsigned stray_every;   /* every Nth ADC sample: a full-scale sample in the signal's own direction */
static struct { int64_t t0, off, silent_from; int amp, dc, noise; size_t idx; uint32_t rng; } pb;
static double tape_x(uint64_t t_us);
static void pb_start(int64_t off_us, int amp, int dc, int noise)
{
    pb.t0 = (int64_t)now_us; pb.off = off_us; pb.amp = amp; pb.dc = dc; pb.noise = noise; pb.idx = 0;
    pb.silent_from = 0; pb.rng = 12345u; ylp = 0; last_us = now_us;
    if (fc_hz < 1e8) {                    /* the deck filter is in steady state for a tape that is already playing */
        for (uint64_t t = now_us - 8000; t < now_us; t += 10)
            ylp += (1.0 - exp(-10e-6 * 2.0 * M_PI * fc_hz)) * (tape_x(t) - ylp);
        pb.idx = 0;
    }
}
/* the tape signal (-1, 0 = silence, +1) at time t */
static double tape_x(uint64_t t_us)
{
    int64_t tt = (int64_t)(((double)t_us - (double)pb.t0) * speed) + pb.off;
    if (tt < 0 || !n_pbe || (uint64_t)tt >= pbe[n_pbe - 1].t + 1000 || (pb.silent_from && tt >= pb.silent_from)) return 0.0;
    while (pb.idx + 1 < n_pbe && pbe[pb.idx + 1].t <= (uint64_t)tt) pb.idx++;
    return (pbe[pb.idx].t <= (uint64_t)tt && pbe[pb.idx].v) ? 1.0 : -1.0;
}
static uint16_t hk_adc(void)
{
    now_us += 2;                                                   /* one ADC conversion */
    /* the deck's roll-off keeps evolving while the reader is busy (printing, sleeping): step it in <= 10 us slices */
    uint64_t t = last_us; last_us = now_us;
    double xin;
    if (fc_hz >= 1e8) { xin = tape_x(now_us); ylp = xin; }
    else {                                   /* tape_x() only moves forward in time: step first, read "now" last */
        while (t < now_us) {
            uint64_t step = now_us - t > 10 ? 10 : now_us - t; t += step;
            ylp += (1.0 - exp(-(double)step * 1e-6 * 2.0 * M_PI * fc_hz)) * (tape_x(t) - ylp);
        }
        xin = tape_x(now_us);
    }
    int silent = (xin == 0.0);
    int lvl = pb.dc + (int)(ylp * pb.amp / 2.0 + (ylp >= 0 ? 0.5 : -0.5));
    if (pb.noise) { pb.rng = pb.rng * 1103515245u + 12345u; lvl += (int)((pb.rng >> 16) % (2u * pb.noise + 1u)) - pb.noise; }
    if (stray_every && !silent && (now_us / 2) % stray_every == 0) lvl = ylp >= 0 ? 4095 : 0;
    return (uint16_t)(lvl < 0 ? 0 : lvl > 4095 ? 4095 : lvl);
}

static char out[1 << 18]; static size_t outn;
static void     hk_putc(char c)   { if (outn < sizeof out - 1) out[outn++] = c; now_us += 5; }
#ifndef FLUSH_US
#define FLUSH_US 5000
#endif
static void     hk_flush(void)    { now_us += FLUSH_US; }              /* a console flush costs 5 ms */
static uint64_t key_at = UINT64_MAX; static unsigned key_polls;
static unsigned key_cost_us;                                           /* time a key poll takes (real hardware: a few us) */
static bool     hk_key(void)      { key_polls++; now_us += key_cost_us; return now_us >= key_at; }
static uint8_t  tmem[65536];
static uint8_t  hk_rd(uint16_t a) { return tmem[a]; }
static void     hk_wr(uint16_t a, uint8_t v) { tmem[a] = v; }
static const aci_host_t host = { hk_rd, hk_wr, hk_putc, hk_flush, hk_key };

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("  FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

static void reset_out(void) { outn = 0; out[0] = 0; }
/* the N-th output line (split on CR) */
static int  nlines(void)  { int n = 0; for (size_t i = 0; i < outn; i++) if (out[i] == '\r') n++; return n; }
static int  count_lines_with(const char *s)
{
    int n = 0; size_t st = 0; out[outn] = 0;
    for (size_t i = 0; i < outn; i++) if (out[i] == '\r') { out[i] = 0; if (strstr(out + st, s)) n++; out[i] = '\r'; st = i + 1; }
    return n;
}
static int  longest_line(void) { int best = 0; size_t st = 0; for (size_t i = 0; i < outn; i++) if (out[i] == '\r') { if ((int)(i - st) > best) best = (int)(i - st); st = i + 1; } return best; }
static int  has(const char *s) { out[outn] = 0; return strstr(out, s) != NULL; }
/* block status lines look like "B07 E0003 WK0185 TY1100 C12% OK": count them / read the E value of block n */
static int  count_block_lines(void)
{
    int n = 0; size_t st = 0;
    for (size_t i = 0; i < outn; i++) if (out[i] == '\r') { if (out[st] == 'B' && out[st + 1] >= '0' && out[st + 1] <= '9') n++; st = i + 1; }
    return n;
}
static int  blk_err(int blk)
{
    char key[16]; snprintf(key, sizeof key, "B%02d E", blk); out[outn] = 0;
    const char *p = strstr(out, key); return p ? atoi(p + 5) : -1;
}
static int  bad_bytes(void)                       /* from "DONE: 22528 BYTES, 0 BAD", or -1 if there is no summary */
{
    out[outn] = 0; const char *p = strstr(out, "BYTES, "); return p ? atoi(p + 7) : -1;
}

static void use_recorded(void)    { pbe = realloc(pbe, n_edges * sizeof *pbe); memcpy(pbe, edges, n_edges * sizeof *pbe); n_pbe = n_edges; }
static void run_x(int64_t off_us, int amp, int dc, int noise, const char **ret)
{
    reset_out(); now_us = 50000000ULL; pb_start(off_us, amp, dc, noise); key_at = UINT64_MAX;
    *ret = aci_tape_test_read(&host);
}

int main(void)
{
    stub_time_hook = hk_time; stub_sleep_hook = hk_sleep; stub_gpio_put_hook = hk_gpio_put; stub_adc_hook = hk_adc;
    const char *r;

    /* =============================== Z: the waveform =============================== */
    printf("Z (write test): waveform\n");
    reset_out(); now_us = 1000000; wstart = now_us; recording = 1; key_at = UINT64_MAX;
    r = aci_tape_test_write(&host);
    recording = 0;
    double secs = (double)(now_us - wstart) / 1e6;
    printf("  duration %.1f s, %zu edges, output: %d lines\n", secs, n_edges, nlines());
    CHECK(r == NULL);
    CHECK(secs >= 150.0 && secs <= 165.0);                           /* "2-3 minutes" */
    CHECK(longest_line() < 40);                                       /* fits the 40-column Apple-1 screen */
    CHECK(has("START RECORDING"));
    /* independent decode of the waveform against the format spec (not using the reader under test) */
    size_t nr = 0; uint64_t *R = malloc(n_edges * sizeof *R);
    for (size_t i = 0; i < n_edges; i++) if (edges[i].v == 1) R[nr++] = edges[i].t;
    size_t j = 0; int spec_ok = 1;
    for (int i = 0; i < TT_LEADER_CYCLES; i++, j++) if (R[j + 1] - R[j] != 1000) spec_ok = 0;   /* 10 s leader, last one ends at the sync */
    CHECK(spec_ok);
    uint64_t sync_rise = R[j];                                        /* j == TT_LEADER_CYCLES */
    size_t e0 = 0; while (edges[e0].t != sync_rise) e0++;
    CHECK(edges[e0 + 1].t - edges[e0].t == 250);                      /* sync: 250 us high ... */
    CHECK(R[j + 1] - R[j] == 750);                                    /* ... 500 us low, then bit 7 starts */
    j++;
    int blocks_ok = 1, pattern_ok = 1;
    for (int blk = 0; blk < TT_BLOCKS; blk++) {
        for (int k = 0; k < TT_BLOCK_BYTES; k++) {
            int byte = 0;
            for (int bit = 7; bit >= 0; bit--, j++) {
                uint64_t p = R[j + 1] - R[j];
                if (p != 1000 && p != 500) pattern_ok = 0;
                if (p == 1000) byte |= 1 << bit;
            }
            if (byte != (k & 0xFF)) pattern_ok = 0;
        }
        if (blk + 1 < TT_BLOCKS) {
            for (int g = 0; g < TT_GAP_CYCLES; g++, j++) if (R[j + 1] - R[j] != 1000) blocks_ok = 0;   /* 0.3 s tone */
            if (R[j + 1] - R[j] != 750) blocks_ok = 0;                                               /* sync */
            j++;
        }
    }
    CHECK(pattern_ok); CHECK(blocks_ok);
    CHECK(j + 1 == nr);                                               /* only the stop cycle's rising edge remains */
    printf("  spec decode: leader/sync/%d blocks x %d bytes, gaps and stop cycle all as specified\n", TT_BLOCKS, TT_BLOCK_BYTES);
    free(R);

    /* ====== the PRODUCTION reader (aci.c) can read block 0 of the test tape ====== */
    printf("production reader reads block 0 of the Z tape\n");
    use_recorded(); now_us = 50000000ULL; pb_start(3000000, 1800, 2048, 10); memset(tmem, 0xEE, sizeof tmem);
    range_t rg = { 0x0200, 0x03FF };
    r = tape_audio_read(&host, &rg, 1);
    CHECK(r == NULL);
    int prod_ok = 1; for (int k = 0; k < 512; k++) if (tmem[0x200 + k] != (uint8_t)k) prod_ok = 0;
    CHECK(prod_ok);

    /* ====== key polling during Z costs real time: write it pessimistically (50 us per poll) and read it back ====== */
    printf("Z with a 50 us key poll (stretches a cycle now and then) read back by X\n");
    key_cost_us = 50; n_edges = 0; reset_out(); now_us = 1000000; wstart = now_us; recording = 1; key_at = UINT64_MAX;
    r = aci_tape_test_write(&host); recording = 0; key_cost_us = 0;
    CHECK(r == NULL);
    use_recorded(); run_x(2000000, 1800, 2048, 10, &r);
    CHECK(r == NULL); CHECK(has("DONE: 22528 BYTES, 0 BAD"));

    /* =============================== X: nominal ===================================== */
    printf("X (read test): good level, starts 3 s before the tape\n");
    run_x(-3000000, 1800, 2048, 10, &r);
    CHECK(r == NULL);
    CHECK(has("DONE: 22528 BYTES, 0 BAD")); CHECK(has("RESULT: OK")); CHECK(has("TAPE LEVEL IS GOOD"));
    CHECK(count_block_lines() == TT_BLOCKS);
    CHECK(count_lines_with("WAIT NO TONE") >= 2); CHECK(has("LOCK WK"));                         /* meter ran before the tape */
    CHECK(longest_line() < 40);
    CHECK(blk_err(TT_BLOCKS) == 0);
    printf("  %d output lines; last block line: ", nlines());
    { out[outn] = 0; char *p = strstr(out, "B44 E"); if (p) { char *e = strchr(p, '\r'); *e = 0; printf("%s\n", p); *e = '\r'; } }

    /* the situation seen on real hardware: a noisy idle input before PLAY, then a full-scale (clipped) tone.
     * Noise crossings are not the signal; they must not produce "LOW" lines, and the LOCK line must show the tone. */
    printf("X: noisy idle input before the tone (+/-150 counts of hiss), then a saturated tone\n");
    run_x(-3000000, 8000, 2048, 150, &r);
    CHECK(r == NULL); CHECK(has("DONE: 22528 BYTES, 0 BAD")); CHECK(has("RESULT: OK"));
    CHECK(count_lines_with("WAIT NO TONE") >= 2);                      /* hiss is "no tone", not a weak signal */
    CHECK(!has(" LOW\r")); CHECK(!has("MARG"));                            /* not on any WAIT/LOCK/block line */
    CHECK(has("LOCK WK1") || has("LOCK WK2"));                          /* the LOCK line reflects the tone: ~1000+ counts */
    CHECK(has("SIGNAL SLAMS BOTH ADC LIMITS"));
    { out[outn] = 0; char *q = out; int shown = 0;                      /* the opening lines, as the user sees them */
      while (*q && shown < 6) { char *e = strchr(q, '\r'); if (!e) break; *e = 0; printf("    | %s\n", q); *e = '\r'; q = e + 1; shown++; } }

    printf("X: tape speed error (cassette wow): -15 %%, -10 %%, +10 %%, +15 %%\n");
    { static const double sp[] = { 0.85, 0.90, 1.10, 1.15 };
      for (unsigned i = 0; i < 4; i++) {
          speed = sp[i]; run_x(2000000, 1800, 2048, 10, &r);
          CHECK(r == NULL); CHECK(has("DONE: 22528 BYTES, 0 BAD")); CHECK(has("RESULT: OK"));
      }
      speed = 1.0; }

    printf("X: joins the tape part-way through the leader (offset 4.2 s) and with DC offset + noise\n");
    run_x(4200000, 1500, 2200, 150, &r);
    CHECK(r == NULL); CHECK(has("DONE: 22528 BYTES, 0 BAD")); CHECK(has("RESULT: OK"));

    /* =============================== X: level verdicts ============================== */
    printf("X: verdicts follow how far the weakest half-cycles swing past the threshold, NOT how big the signal looks\n");
    run_x(2000000, 100, 2048, 3, &r);   CHECK(r == NULL); CHECK(has("RESULT: LOW"));      CHECK(has("RAISE THE PLAYBACK VOLUME"));
    run_x(2000000, 180, 2048, 3, &r);   CHECK(r == NULL); CHECK(has("RESULT: MARGINAL")); CHECK(has("RAISE THE VOLUME A LITTLE")); CHECK(has(", 0 BAD"));
    run_x(2000000, 400, 2048, 3, &r);   CHECK(r == NULL); CHECK(has("RESULT: OK"));
    run_x(2000000, 3500, 2048, 5, &r);  CHECK(r == NULL); CHECK(has("RESULT: OK")); CHECK(has(", 0 BAD"));
    /* the case that prompted this: a signal pinned at the ADC limits decodes perfectly, so it must read OK
     * and must NEVER tell the user to lower the volume */
    run_x(2000000, 8000, 2048, 5, &r);  CHECK(r == NULL); CHECK(has("RESULT: OK")); CHECK(has(", 0 BAD"));
    CHECK(has("CLIPPED HALF-CYCLES 100%")); CHECK(has("SIGNAL SLAMS BOTH ADC LIMITS")); CHECK(has("IT READS FINE, BUT LOWER IS SAFER"));
    CHECK(!has("LOWER THE VOLUME")); CHECK(!has("TRY LOWER")); CHECK(!has("HIGH")); CHECK(!has(" LOW\r"));
    CHECK(has("TYPICAL SWING 20") && has("% OF MAX"));                  /* a saturated signal swings ~2047 counts = ~100 % of the maximum */
    printf("  LOW / MARGINAL / OK as expected; a 100%% clipped signal is OK and gets no 'lower the volume' advice\n");

    printf("X: a few stray full-scale samples (in the signal's own direction) do not change the verdict\n");
    run_x(2000000, 1800, 2048, 5, &r);  CHECK(r == NULL); CHECK(has("RESULT: OK")); int clean_bad = bad_bytes();
    stray_every = 1850;                                              /* a full-scale sample every ~3.7 ms */
    run_x(2000000, 1800, 2048, 5, &r);  CHECK(r == NULL); CHECK(has("RESULT: OK")); CHECK(bad_bytes() == clean_bad && clean_bad == 0); CHECK(!has("LOWER THE VOLUME"));
    stray_every = 0;

    /* no usable signal: below the +/-45 edge-detector margin; the user stops it with a key */
    printf("X: signal below the edge-detector margin, stopped by a key\n");
    reset_out(); now_us = 50000000ULL; pb_start(0, 60, 2048, 3); key_at = now_us + 6000000; key_polls = 0;
    r = aci_tape_test_read(&host);
    CHECK(r && !strcmp(r, "ABORTED")); CHECK(count_lines_with("WAIT NO TONE PP 00") >= 4);       /* it says "no tone" and shows the tiny PP */

    /* =============================== X: damaged tape ================================ */
    printf("X: one pulse missing in block 7 -> only that block is damaged, later blocks resync\n");
    {
        use_recorded();
        /* find the rising edge of bit 100 of block 6 (0-based) and delete that pulse (rise + fall) */
        size_t rise_idx = 0, count = 0; size_t target = (size_t)TT_LEADER_CYCLES + 1 + (size_t)6 * (TT_BLOCK_BYTES * 8 + TT_GAP_CYCLES + 1) + 100;
        for (size_t i = 0; i < n_pbe; i++) if (pbe[i].v == 1) { if (count++ == target) { rise_idx = i; break; } }
        memmove(&pbe[rise_idx], &pbe[rise_idx + 2], (n_pbe - rise_idx - 2) * sizeof *pbe); n_pbe -= 2;
        reset_out(); now_us = 50000000ULL; pb_start(2000000, 1800, 2048, 10); key_at = UINT64_MAX;
        r = aci_tape_test_read(&host);
        CHECK(r == NULL);
        int e6 = blk_err(6), e7 = blk_err(7), e44 = blk_err(TT_BLOCKS);
        printf("  cumulative errors: after block 6 = %d, after block 7 = %d, at the end = %d\n", e6, e7, e44);
        CHECK(e6 == 0); CHECK(e7 > 0 && e7 < 512); CHECK(e44 == e7);                         /* damage confined to block 7 */
        CHECK(count_block_lines() == TT_BLOCKS);
        CHECK(has("ERRORS AT GOOD LEVEL: RE-RECORD"));
        use_recorded();
    }

    printf("X: signal vanishes 60 s into the tape\n");
    reset_out(); now_us = 50000000ULL; pb_start(2000000, 1800, 2048, 10); pb.silent_from = 60000000; key_at = UINT64_MAX;
    r = aci_tape_test_read(&host);
    CHECK(r && !strcmp(r, "SIGNAL LOST")); CHECK(has("SIGNAL LOST IN BLOCK") || has("NO TONE AFTER") || has("NO SYNC AFTER"));
    CHECK(has("ENDED EARLY")); CHECK(has("RESULT:"));
    { out[outn] = 0; char *p = strstr(out, "ENDED EARLY"); if (p) { char *e = strchr(p, '\r'); *e = 0; printf("  %s\n", p); *e = '\r'; } }

    /* ====== X versus the production reader on band-limited tape channels, across volume settings ====== */
    printf("X agrees with the production reader (R) on deck roll-off channels at every volume (X stopped after ~30 s)\n");
    {
        static const double fcs[] = { 1e9, 1500.0, 500.0 };
        static const double gains[] = { 100, 150, 200, 300, 400, 600, 800, 1200, 1800, 3600, 8000 };
        int agree = 0, total = 0, x_ok_while_r_fails = 0, r_ok_but_x_wrong = 0;
        use_recorded();
        for (unsigned f = 0; f < 3; f++) for (unsigned g = 0; g < sizeof gains / sizeof *gains; g++) {
            fc_hz = fcs[f];
            now_us = 50000000ULL; pb_start(2000000, (int)gains[g], 2048, 3);
            range_t rg2 = { 0x0200, 0x03FF }; memset(tmem, 0xEE, sizeof tmem);
            const char *pr = tape_audio_read(&host, &rg2, 1); int pbad = 0;
            for (int k = 0; k < 512; k++) if (tmem[0x200 + k] != (uint8_t)k) pbad++;
            int r_ok = (pr == NULL && pbad == 0);
            reset_out(); now_us = 50000000ULL; pb_start(2000000, (int)gains[g], 2048, 3); key_at = now_us + 30000000ULL;
            r = aci_tape_test_read(&host); key_at = UINT64_MAX;
            int has_summary = has("WEAKEST SWING"); int xb = bad_bytes();
            int x_decoded = has_summary && xb == 0;
            total++;
            if (r_ok == x_decoded) agree++;
            else { out[outn] = 0; printf("  DISAGREE fc=%.0f gain=%.0f: R %s(%d bad) | X returned %s, summary=%d, bad=%d\n", fcs[f], gains[g],
                                         pr ? pr : "ok", pbad, r ? r : "NULL", has_summary, xb);
                   char *q = out; int shown = 0; while (*q && shown < 6) { char *e = strchr(q, '\r'); if (!e) break; *e = 0; printf("      | %s\n", q); *e = '\r'; q = e + 1; shown++; } }
            if (has("RESULT: OK") && !r_ok) x_ok_while_r_fails++;      /* X must never call it OK when R cannot read it */
            if (r_ok && !x_decoded) r_ok_but_x_wrong++;                /* and X must read whatever R can */
        }
        fc_hz = 1e9;
        printf("  %d channel/volume combinations: X decodes exactly when R does in %d; X said OK while R failed: %d; R OK but X not: %d\n",
               total, agree, x_ok_while_r_fails, r_ok_but_x_wrong);
        CHECK(agree == total); CHECK(x_ok_while_r_fails == 0); CHECK(r_ok_but_x_wrong == 0);
    }

    /* =============================== abort keys ===================================== */
    printf("abort: key during X data, and during Z leader / data\n");
    reset_out(); now_us = 50000000ULL; pb_start(2000000, 1800, 2048, 10); key_at = now_us + 40000000; /* ~ block 10 */
    r = aci_tape_test_read(&host);
    CHECK(r && !strcmp(r, "ABORTED")); CHECK(has("STOPPED:")); CHECK(count_block_lines() > 3 && count_block_lines() < TT_BLOCKS);
    reset_out(); now_us = 1000000; key_at = now_us + 3000000; recording = 0;
    r = aci_tape_test_write(&host);
    CHECK(r && !strcmp(r, "ABORTED")); CHECK((double)(now_us - 1000000) < 5.0e6);                 /* stopped in the leader */
    reset_out(); now_us = 1000000; key_at = now_us + 30000000;
    r = aci_tape_test_write(&host);
    CHECK(r && !strcmp(r, "ABORTED")); CHECK((double)(now_us - 1000000) < 33.0e6);                /* stopped in the data */
    key_at = UINT64_MAX;

    /* ============================ no callbacks (NULL) is fine ======================== */
    printf("host without flush/key callbacks still works\n");
    { aci_host_t bare = { hk_rd, hk_wr, hk_putc, NULL, NULL };
      reset_out(); now_us = 50000000ULL; pb_start(2000000, 1800, 2048, 10);
      r = aci_tape_test_read(&bare); CHECK(r == NULL); CHECK(has("DONE: 22528 BYTES, 0 BAD")); }

    printf(fails ? "  => %d of %d checks FAILED\n" : "  => all %d checks passed\n", fails ? fails : checks, checks);
    return fails != 0;
}
