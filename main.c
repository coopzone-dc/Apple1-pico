/*
 * Apple-1 emulator for Raspberry Pi Pico (RP2040) / Pico 2 (RP2350).
 * USB CDC0 is the keyboard/display console; USB CDC1 is the emulated ACIA.
 *
 * Memory map
 *   $0000-$BFFF  RAM   (48 KB, contiguous)
 *   $C000-$C0FF  Cassette interface I/O - RESERVED. $C0F0 = emulator trap register
 *   $C100-$C1FF  Emulated cassette interface ROM (C100R), "tape" = file on SD card
 *   $C200-$C3FF  RAM
 *   $C400-$C4FF  RAM, or 68B50 ACIA I/O when APPLE1_ENABLE_ACIA=1
 *   $C500        Optional four-LED output latch (APPLE1_ENABLE_LED_LATCH)
 *   $C501-$CFFF  RAM
 *   $D000-$D0FF  6821 PIA (keyboard/display at $D010-$D013)
 *   $D100-$FEFF  RAM   (e.g. BASIC at $E000-$EFFF if flagged AUTO in <APPLE1_ROOT>/tape)
 *   $FF00-$FFFF  Woz Monitor ROM
 *
 * Edit the regions[] table to change the map.
 */
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include "pico/stdlib.h"
#include "pico/stdio_usb.h"
#include "tusb.h"

#include "wozmon.h"       /* wozmon_rom[256]                              */
#include "aci_rom.h"      /* aci_rom[256]: cassette interface ROM at $C100 */
#include "aci.h"          /* SD-card "tape" command executor              */

#ifndef APPLE1_ENABLE_ACIA
#define APPLE1_ENABLE_ACIA 0
#endif
#ifndef APPLE1_ENABLE_LED_LATCH
#define APPLE1_ENABLE_LED_LATCH 0
#endif

#define APP_VERSION "v2.3"

/* ------------------------------------------------------------------------ */
/* Configuration                                                            */
/* ------------------------------------------------------------------------ */
#define CPU_HZ           1022727u  /* Apple-1: 14.31818 MHz / 14                  */
#define THROTTLE         1         /* 0 = run as fast as possible                 */
#define SLICE_CYCLES     1000u     /* emulate ~1 ms, then flush output and sync   */
#define DSP_BUSY_CYCLES  0u        /* 17045 = real 60 char/s display; 0 = instant */
#define KBD_POLL_CYCLES  200u      /* min emulated cycles between USB polls       */
#define RESET_KEY        0x1D      /* Ctrl-]  acts as the Apple-1 RESET button    */
#define LED_FLASH_MS     120       /* on-board LED: flash length / gap            */
#define LED_FLASHES_BOOT 2         /* flashes at power-up                         */
#define LED_FLASHES_RESET 1        /* flashes on Ctrl-] reset                     */
#if APPLE1_ENABLE_LED_LATCH
#define LED_LATCH_ADDR   0xC500u   /* LS373-style output latch                    */
static const uint LED_LATCH_PINS[] = { 2, 3, 4, 5 };
static uint8_t led_latch;

static void led_latch_init(void)
{
    led_latch = 0;
    for (unsigned i = 0; i < sizeof LED_LATCH_PINS / sizeof LED_LATCH_PINS[0]; ++i) {
        uint pin = LED_LATCH_PINS[i];
        gpio_init(pin);
        gpio_put(pin, 0);
        gpio_set_dir(pin, GPIO_OUT);
    }
}

static void led_latch_write(uint8_t value)
{
    led_latch = value;
    gpio_put_masked(0x3Cu, ((uint32_t)value & 0x0Fu) << 2);
}
#endif

/* ------------------------------------------------------------------------ */
/* On-board LED (plain Pico / Pico 2; boards with the LED on the wireless   */
/* chip have no PICO_DEFAULT_LED_PIN and simply get no LED).                */
/* ------------------------------------------------------------------------ */
#ifdef PICO_DEFAULT_LED_PIN
static void led_init(void) { gpio_init(PICO_DEFAULT_LED_PIN); gpio_set_dir(PICO_DEFAULT_LED_PIN, GPIO_OUT); gpio_put(PICO_DEFAULT_LED_PIN, 0); }
static void led_set(bool on) { gpio_put(PICO_DEFAULT_LED_PIN, on); }
#else
static void led_init(void) {}
static void led_set(bool on) { (void)on; }
#endif

static void led_flash(unsigned n)
{
    while (n--) { led_set(true); sleep_ms(LED_FLASH_MS); led_set(false); sleep_ms(LED_FLASH_MS); }
}

/* ------------------------------------------------------------------------ */
/* Memory                                                                   */
/* ------------------------------------------------------------------------ */
enum { K_RAM = 0, K_ROM, K_PIA, K_ACI
#if APPLE1_ENABLE_ACIA
    , K_ACIA
#endif
#if APPLE1_ENABLE_LED_LATCH
    , K_LED_LATCH
#endif
};

static uint8_t  mem[65536];
static uint8_t  kind[256];            /* what each 256-byte page is */
static uint32_t cpu_clk;              /* used by cpu6502.h and the PIA timing */

typedef struct { uint8_t first_page, last_page, kind; } region_t;

/* Applied in order, later entries override earlier ones. */
static const region_t regions[] = {
    { 0x00, 0xFF, K_RAM },    /* default: everything is RAM                */
    { 0xC0, 0xC0, K_ACI },    /* $C000-$C0FF cassette I/O (reserved)       */
    { 0xC1, 0xC1, K_ROM },    /* $C100-$C1FF cassette interface ROM        */
#if APPLE1_ENABLE_ACIA
    { 0xC4, 0xC4, K_ACIA },   /* $C400-$C4FF 68B50 ACIA                     */
#endif
#if APPLE1_ENABLE_LED_LATCH
    { 0xC5, 0xC5, K_LED_LATCH }, /* $C500 output latch; rest of page remains RAM */
#endif
    { 0xD0, 0xD0, K_PIA },    /* $D000-$D0FF keyboard/display PIA          */
    { 0xFF, 0xFF, K_ROM },    /* $FF00-$FFFF Woz Monitor                   */
};

static void map_init(void)
{
    for (unsigned i = 0; i < sizeof regions / sizeof regions[0]; i++)
        for (unsigned pg = regions[i].first_page; pg <= regions[i].last_page; pg++)
            kind[pg] = regions[i].kind;

    memset(mem, 0x00, sizeof mem);
    memset(&mem[0xC000], 0xFF, 0x100);               /* ACI I/O page reads as $FF */
    memcpy(&mem[0xC100], aci_rom, sizeof aci_rom);
    memcpy(&mem[0xFF00], wozmon_rom,   sizeof wozmon_rom);
}

/* ------------------------------------------------------------------------ */
/* USB serial console                                                       */
/* ------------------------------------------------------------------------ */
static char    outbuf[256];
static unsigned outlen;

static void out_flush(void)
{
    if (outlen) {
        stdio_put_string(outbuf, (int)outlen, false, false);
        outlen = 0;
    }
}

static inline void out_char(char c)
{
    if (outlen >= sizeof outbuf - 2) out_flush();
    outbuf[outlen++] = c;
}

static void out_str(const char *s) { while (*s) out_char(*s++); }

/* Character written to the Apple-1 display -> terminal */
static void dsp_putc(uint8_t v)
{
    v &= 0x7F;
    /* The Woz Monitor's reset code does STY DSP with Y=$7F. After a real RESET the PIA is
     * cleared so that write only reaches the data-direction register, but a soft reset
     * (CALL -256, JMP $FF00) arrives with the PIA already set up and it would print a
     * stray character. $7F (DEL) is never meant to be displayed, so drop it. */
    if (v == 0x7F)       return;
    if (v == 0x0D)       { out_char('\r'); out_char('\n'); }
    else if (v >= 0x60)  out_char((char)(v - 0x20));   /* display is upper case only */
    else if (v >= 0x20)  out_char((char)v);
    /* other control codes are ignored, like the real display */
}

static bool reset_req;
static int  last_in;

/* Pull one usable key from USB into the PIA latch (if any is waiting). */
static void kbd_poll(void);

/* ------------------------------------------------------------------------ */
/* 6821 PIA at $D010-$D013                                                  */
/*   $D010 KBD   keyboard data   (bit 7 always 1)                           */
/*   $D011 KBDCR keyboard ctrl   (bit 7 = key ready)                        */
/*   $D012 DSP   display data    (bit 7 = display busy when read)           */
/*   $D013 DSPCR display ctrl                                               */
/* Bit 2 of each control register selects data register (1) or DDR (0).     */
/* ------------------------------------------------------------------------ */
static struct {
    uint8_t  kbd_ddr, kbdcr, dsp_ddr, dspcr, dsp_last;
    uint8_t  key;
    bool     key_ready, dsp_busy;
    uint32_t dsp_busy_until, last_poll;
} pia;

static void kbd_poll(void)
{
    for (;;) {
        int c = getchar_timeout_us(0);
        if (c < 0) return;                       /* nothing waiting */
        c &= 0xFF;

        if (c == RESET_KEY) { reset_req = true; return; }
        if (c == '\n' && last_in == '\r') { last_in = 0; continue; }   /* CRLF -> one CR */
        last_in = c;

        if (c == '\n')                    c = '\r';
        else if (c == 0x08 || c == 0x7F)  c = '_';          /* rubout */
        else if (c >= 'a' && c <= 'z')    c -= 0x20;        /* upper case only */
        if (c > 0x5F) continue;                             /* not on an Apple-1 keyboard */

        pia.key = (uint8_t)c;
        pia.key_ready = true;
        return;
    }
}

static uint8_t pia_read(uint16_t addr)
{
    if ((addr & 0xFFF0) != 0xD010) return 0xFF;

    switch (addr & 3) {
    case 0:  /* KBD */
        if (pia.kbdcr & 4) { pia.key_ready = false; return pia.key | 0x80; }
        return pia.kbd_ddr;
    case 1:  /* KBDCR */
        if (!pia.key_ready && (uint32_t)(cpu_clk - pia.last_poll) >= KBD_POLL_CYCLES) {
            pia.last_poll = cpu_clk;
            kbd_poll();
        }
        return (uint8_t)((pia.kbdcr & 0x7F) | (pia.key_ready ? 0x80 : 0));
    case 2:  /* DSP */
        if (!(pia.dspcr & 4)) return pia.dsp_ddr;
        if (pia.dsp_busy && (int32_t)(cpu_clk - pia.dsp_busy_until) >= 0) pia.dsp_busy = false;
        return (uint8_t)((pia.dsp_last & 0x7F) | (pia.dsp_busy ? 0x80 : 0));
    default: /* DSPCR */
        return pia.dspcr;
    }
}

static void pia_write(uint16_t addr, uint8_t v)
{
    if ((addr & 0xFFF0) != 0xD010) return;

    switch (addr & 3) {
    case 0: if (!(pia.kbdcr & 4)) pia.kbd_ddr = v; break;
    case 1: pia.kbdcr = v & 0x3F; break;
    case 2:
        if (pia.dspcr & 4) {
            pia.dsp_last = v;
            dsp_putc(v);
            if (DSP_BUSY_CYCLES) { pia.dsp_busy = true; pia.dsp_busy_until = cpu_clk + DSP_BUSY_CYCLES; }
        } else {
            pia.dsp_ddr = v;      /* Woz Monitor writes $7F here at reset: no output */
        }
        break;
    case 3: pia.dspcr = v & 0x3F; break;
    }
}

/* ------------------------------------------------------------------------ */
/* Cassette interface                                                       */
/* The ROM at $C100 reads a command line into $0200, then writes to the     */
/* trap register; the SD-card "tape" operation runs here (aci.c).           */
/* ------------------------------------------------------------------------ */
static uint8_t aci_mem_read(uint16_t a)
{
#if APPLE1_ENABLE_LED_LATCH
    return a == LED_LATCH_ADDR ? led_latch : mem[a];
#else
    return mem[a];
#endif
}
static void aci_mem_write(uint16_t a, uint8_t v)
{
    uint8_t k = kind[a >> 8];
#if APPLE1_ENABLE_LED_LATCH
    if (k == K_RAM || (k == K_LED_LATCH && a != LED_LATCH_ADDR)) mem[a] = v;
#else
    if (k == K_RAM) mem[a] = v;
#endif
}
static void    aci_autoload_mem_write(uint16_t a, uint8_t v)
{
    uint8_t k = kind[a >> 8];
#if APPLE1_ENABLE_LED_LATCH
    if (k == K_RAM || k == K_ROM || (k == K_LED_LATCH && a != LED_LATCH_ADDR)) mem[a] = v;
#else
    if (k == K_RAM || k == K_ROM) mem[a] = v;
#endif
}
static void    aci_put(char c)                      { dsp_putc((uint8_t)c); }

static const aci_host_t aci_host = {
    aci_mem_read, aci_mem_write, aci_autoload_mem_write, aci_put
};

static bool aci_return_to_monitor;

static uint8_t aci_read(uint16_t addr)
{
    if (addr == ACI_STATUS_ADDR) return aci_return_to_monitor ? 1 : 0;
    return 0xFF;
}
static void    aci_write(uint16_t addr, uint8_t v)
{
    (void)v;
    if (addr == ACI_TRAP_ADDR) {
        led_set(true);                      /* LED on while the SD card is busy */
        aci_return_to_monitor = aci_execute(&aci_host);
        led_set(false);
    }
}

/* ------------------------------------------------------------------------ */
/* Polled 68B50 ACIA at $C400/$C401. The simulated ACIA clock is 19.2 kHz, */
/* limiting the fastest supported setting to 19,200 baud at divide-by-1.  */
#if APPLE1_ENABLE_ACIA
#define ACIA_CLOCK_HZ       19200u
#define ACIA_TX_QUEUE_SIZE  128u
#define ACIA_STATUS_RDRF    0x01
#define ACIA_STATUS_TDRE    0x02
#define ACIA_STATUS_OVRN    0x20
#define ACIA_STATUS_FE      0x10
#define ACIA_STATUS_PE      0x40

static struct {
    uint8_t control, rx_data, rx_errors;
    bool rx_full;
    uint8_t tx_queue[ACIA_TX_QUEUE_SIZE];
    unsigned tx_head, tx_count;
    uint64_t tx_next_us;
} acia;

static void acia_reset(void)
{
    memset(&acia, 0, sizeof acia);
}

static unsigned acia_baud(void)
{
    switch (acia.control & 3) {
    case 0: return ACIA_CLOCK_HZ;
    case 1: return ACIA_CLOCK_HZ / 16;
    case 2: return ACIA_CLOCK_HZ / 64;
    default: return 0; /* master reset */
    }
}

static unsigned acia_frame_bits(void)
{
    unsigned c = acia.control;
    unsigned data_bits = (c & 0x10) ? 8 : 7;
    unsigned parity_bits = ((c & 0x10) && !(c & 0x08)) ? 0 : 1;
    unsigned stop_bits = (c & 0x08) ? 1 : 2;
    return 1 + data_bits + parity_bits + stop_bits; /* start + payload + parity + stop */
}

static uint8_t acia_status(void)
{
    uint8_t s = 0;
    if (acia.rx_full) s |= ACIA_STATUS_RDRF | acia.rx_errors;
    if (acia.tx_count < ACIA_TX_QUEUE_SIZE) s |= ACIA_STATUS_TDRE;
    return s;
}

static uint8_t acia_read(uint16_t addr)
{
    if (addr & 1) {
        uint8_t value = acia.rx_data;
        acia.rx_full = false;
        acia.rx_errors = 0;
        return value;
    }
    return acia_status();
}

static void acia_write(uint16_t addr, uint8_t value)
{
    if (!(addr & 1)) {
        acia.control = value;
        if ((value & 3) == 3) acia_reset();
        return;
    }
    if (acia.tx_count < ACIA_TX_QUEUE_SIZE) {
        unsigned tail = (acia.tx_head + acia.tx_count) % ACIA_TX_QUEUE_SIZE;
        acia.tx_queue[tail] = value;
        ++acia.tx_count;
    }
}

/* Move incoming CDC1 bytes into the ACIA receive register and clock queued
 * transmit characters to CDC1 at the baud selected through the control bits. */
static void acia_service(void)
{
    /* Keep bytes in TinyUSB's receive FIFO until the 6502 has consumed the
     * current ACIA receive register. Draining the FIFO here used to discard
     * every byte after the first one in a USB packet. */
    if (!acia.rx_full && tud_cdc_n_available(1)) {
        uint8_t value;
        if (tud_cdc_n_read(1, &value, 1) == 1) {
            acia.rx_data = value;
            acia.rx_full = true;
        }
    }

    unsigned baud = acia_baud();
    if (!baud) return;
    uint64_t now = time_us_64();
    if (acia.tx_count && !acia.tx_next_us) acia.tx_next_us = now;
    while (acia.tx_count && now >= acia.tx_next_us) {
        uint8_t value = acia.tx_queue[acia.tx_head];
        if (tud_cdc_n_connected(1)) {
            if (!tud_cdc_n_write_available(1)) break;
            tud_cdc_n_write(1, &value, 1);
            tud_cdc_n_write_flush(1);
        }
        acia.tx_head = (acia.tx_head + 1) % ACIA_TX_QUEUE_SIZE;
        --acia.tx_count;
        uint64_t frame_us = ((uint64_t)acia_frame_bits() * 1000000ull + baud - 1) / baud;
        if (!frame_us) frame_us = 1;
        acia.tx_next_us += frame_us;
    }
}
#endif /* APPLE1_ENABLE_ACIA */

/* ------------------------------------------------------------------------ */
/* CPU bus                                                                  */
/* ------------------------------------------------------------------------ */
static uint8_t __not_in_flash_func(special_read)(uint16_t addr)
{
    uint8_t k = kind[addr >> 8];
    if (k == K_PIA) return pia_read(addr);
#if APPLE1_ENABLE_ACIA
    if (k == K_ACIA) return acia_read(addr);
#endif
#if APPLE1_ENABLE_LED_LATCH
    if (k == K_LED_LATCH) return addr == LED_LATCH_ADDR ? led_latch : mem[addr];
#endif
    return aci_read(addr);
}

static void __not_in_flash_func(special_write)(uint16_t addr, uint8_t v)
{
    uint8_t k = kind[addr >> 8];
    if (k == K_PIA) pia_write(addr, v);
#if APPLE1_ENABLE_ACIA
    else if (k == K_ACIA) acia_write(addr, v);
#endif
#if APPLE1_ENABLE_LED_LATCH
    else if (k == K_LED_LATCH) {
        if (addr == LED_LATCH_ADDR) led_latch_write(v);
        else mem[addr] = v;
    }
#endif
    else aci_write(addr, v);
}

static inline uint8_t bus_read(uint16_t addr)
{
    if (__builtin_expect(kind[addr >> 8] >= K_PIA, 0)) return special_read(addr);
    return mem[addr];                    /* RAM and ROM read the same way */
}

static inline void bus_write(uint16_t addr, uint8_t v)
{
    uint8_t k = kind[addr >> 8];
    if (__builtin_expect(k == K_RAM, 1)) mem[addr] = v;
    else if (k >= K_PIA)                 special_write(addr, v);
    /* K_ROM: write ignored */
}

#include "cpu6502.h"

/* ------------------------------------------------------------------------ */
static void machine_reset(void)
{
    memset(&pia, 0, sizeof pia);         /* RESET also clears the PIA registers */
#if APPLE1_ENABLE_ACIA
    acia_reset();
#endif
    last_in = 0;
    reset_req = false;
    cpu_reset();                         /* RAM contents are left alone, as on hardware */
}

int main(void)
{
    tusb_init();                         /* custom descriptors expose configured CDC ports */
    stdio_init_all();
    led_init();
#if APPLE1_ENABLE_LED_LATCH
    led_latch_init();                    /* GP2-GP5 start low */
#endif
    led_flash(LED_FLASHES_BOOT);         /* power-up: sign of life even with no terminal */
    map_init();

    uint64_t cdc0_stable_since = 0;
    for (;;) {
        tud_task();                        /* service control and CDC transfers */
        if (stdio_usb_connected()) {
            uint64_t now = time_us_64();
            if (!cdc0_stable_since) cdc0_stable_since = now;
            if (now - cdc0_stable_since >= 100000) break; /* DTR stable for 100 ms */
        } else {
            cdc0_stable_since = 0;
        }
        sleep_ms(1);
    }

    out_str("\r\nAPPLE-1 ON PICO " APP_VERSION "   (CTRL-] = RESET)\r\n");
    out_flush();                         /* show the banner before SD-card autoload */
    stdio_flush();                       /* drain CDC0 before starting lengthy SD work */

    led_set(true);
    int loaded = aci_autoload(&aci_host);
    led_set(false);

    if (loaded < 0) {
        out_str("NO SD CARD\r\n");
    }
    out_flush();
    machine_reset();

    uint64_t t0 = time_us_64();
    uint64_t emu_cycles = 0;

    for (;;) {
        emu_cycles += cpu_run(SLICE_CYCLES);
        tud_task();
#if APPLE1_ENABLE_ACIA
        acia_service();
#endif
        out_flush();

        if (reset_req) {
            machine_reset();
            led_flash(LED_FLASHES_RESET);
            t0 = time_us_64();
            emu_cycles = 0;
            continue;
        }

#if THROTTLE
        uint64_t target = t0 + (emu_cycles * 1000000ull) / CPU_HZ;
        uint64_t now = time_us_64();
        if (now > target + 20000) t0 += now - target;       /* fell behind: resync, don't sprint */
        else while (time_us_64() < target) tight_loop_contents();
#endif
    }
}
