/*
 * Apple-1 emulator for Raspberry Pi Pico (RP2040) / Pico 2 (RP2350).
 * Console (keyboard + display) is the USB CDC serial port.
 *
 * Memory map
 *   $0000-$7FFF  RAM   (32 KB, contiguous)
 *   $8000-$BFFF  EXTERNAL BUS (ext_bus.c)   - RAM if -DEXT_BUS=OFF or -DEXT_WIN_8000=OFF
 *   $C000-$C0FF  Cassette interface I/O - RESERVED. $C0F0 = emulator trap register
 *   $C100-$C1FF  Emulated cassette interface ROM (C100R), "tape" = file on SD card
 *   $C200-$CFFF  EXTERNAL BUS (ext_bus.c)   - RAM when built with -DEXT_BUS=OFF
 *   $D000-$D0FF  6821 PIA (keyboard/display at $D010-$D013)
 *   $D100-$DFFF  EXTERNAL BUS (ext_bus.c)   - RAM when built with -DEXT_BUS=OFF
 *   $E000-$FEFF  RAM   (e.g. BASIC at $E000-$EFFF if flagged AUTO in <APPLE1_ROOT>/tape)
 *   $FF00-$FFFF  Woz Monitor ROM
 *
 * Edit the regions[] table to change the map.
 *
 * Build switches (cmake -D...):  EXT_BUS, EXT_IRQ, EXT_WIN_8000, AUTO_ROM_OVERWRITE, SYS_CLOCK_KHZ
 * (all ON by default, see CMakeLists.txt / EXT_BUS.md).
 */
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include "pico/stdlib.h"
#include "pico/stdio_usb.h"
#include "hardware/clocks.h"   /* set_sys_clock_khz() */
#include "hardware/vreg.h"

#include "wozmon.h"       /* wozmon_rom[256]                              */
#include "aci_rom.h"      /* aci_rom[256]: cassette interface ROM at $C100 */
#include "aci.h"          /* SD-card "tape" command executor              */
#include "ext_bus.h"      /* external 6502-style bus + PHI2 (PIO)         */

#define APP_VERSION "v3.0"

/* ------------------------------------------------------------------------ */
/* Configuration                                                            */
/* ------------------------------------------------------------------------ */
#ifndef SYS_CLOCK_KHZ
#define SYS_CLOCK_KHZ      200000  /* system clock in kHz (overclock); 0 = SDK default
                                      (125 MHz Pico / 150 MHz Pico 2)            */
#endif
#ifndef SYS_VREG
#define SYS_VREG           VREG_VOLTAGE_1_15   /* core voltage used when overclocking */
#endif
#ifndef EXT_IRQ
#define EXT_IRQ            1       /* /IRQ (GP22) and /NMI (GP21) inputs for the emulated 6502 */
#endif
#ifndef EXT_WIN_8000
#define EXT_WIN_8000       1       /* also map $8000-$BFFF to the external bus    */
#endif
#ifndef AUTO_ROM_OVERWRITE
#define AUTO_ROM_OVERWRITE 1       /* boot-time AUTO images may replace ROM pages
                                      ($FF00 monitor, $C100 ACI ROM)             */
#endif
#define CPU_HZ           1022727u  /* Apple-1: 14.31818 MHz / 14                  */
#define THROTTLE         1         /* 0 = run as fast as possible                 */
#define SLICE_CYCLES     1000u     /* emulate ~1 ms, then flush output and sync   */
#define DSP_BUSY_CYCLES  0u        /* 17045 = real 60 char/s display; 0 = instant */
#define KBD_POLL_CYCLES  200u      /* min emulated cycles between USB polls       */
#define RESET_KEY        0x1D      /* Ctrl-]  acts as the Apple-1 RESET button    */
#define LED_FLASH_MS     120       /* on-board LED: flash length / gap            */
#define LED_FLASHES_BOOT 2         /* flashes at power-up                         */
#define LED_FLASHES_RESET 1        /* flashes on Ctrl-] reset                     */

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
enum { K_RAM = 0, K_ROM, K_PIA, K_ACI, K_EXT };   /* kinds >= K_PIA take the slow path */

static uint8_t  mem[65536];
static uint8_t  kind[256];            /* what each 256-byte page is */
static uint32_t cpu_clk;              /* used by cpu6502.h and the PIA timing */

typedef struct { uint8_t first_page, last_page, kind; } region_t;

/* Applied in order, later entries override earlier ones. */
static const region_t regions[] = {
    { 0x00, 0xFF, K_RAM },    /* default: everything is RAM                */
    { 0xC0, 0xC0, K_ACI },    /* $C000-$C0FF cassette I/O (reserved)       */
    { 0xC1, 0xC1, K_ROM },    /* $C100-$C1FF cassette interface ROM        */
    { 0xD0, 0xD0, K_PIA },    /* $D000-$D0FF keyboard/display PIA          */
#if EXT_BUS_ENABLE && EXT_WIN_8000
    { 0x80, 0xBF, K_EXT },    /* $8000-$BFFF external bus                  */
#endif
#if EXT_BUS_ENABLE
    { 0xC2, 0xCF, K_EXT },    /* $C200-$CFFF external bus                  */
    { 0xD1, 0xDF, K_EXT },    /* $D100-$DFFF external bus                  */
#endif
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
/* True only while aci_autoload() runs at power-up: lets AUTO images replace the
 * built-in ROM pages (e.g. a WOZMON.DAT/.MAP with "AUTO" + "FF00.FFFF").
 * Tape R(ead) commands typed later can never write ROM. */
static bool rom_loading;

/* Tape SAVE/LOAD/AUTO also reach the external windows (e.g. external RAM). */
static uint8_t aci_mem_read(uint16_t a)
{
    if (kind[a >> 8] == K_EXT) return ext_bus_read(a);
    return mem[a];
}
static void aci_mem_write(uint16_t a, uint8_t v)
{
    uint8_t k = kind[a >> 8];
    if (k == K_RAM)      mem[a] = v;
    else if (k == K_EXT) ext_bus_write(a, v);
#if AUTO_ROM_OVERWRITE
    else if (k == K_ROM && rom_loading) mem[a] = v;
#endif
}
static void    aci_put(char c)                      { dsp_putc((uint8_t)c); }

static const aci_host_t aci_host = { aci_mem_read, aci_mem_write, aci_put };

/* ACI ROM reads this after the trap to decide whether a transfer returns to WozMon. */
static bool aci_leave_aci;
static uint8_t aci_read(uint16_t addr)
{
    if (addr == ACI_STATUS_ADDR) return aci_leave_aci ? 0xFF : 0x00;
    return 0xFF;
}
static void    aci_write(uint16_t addr, uint8_t v)
{
    (void)v;
    if (addr == ACI_TRAP_ADDR) {
        led_set(true);                      /* LED on while the SD card is busy */
        aci_leave_aci = aci_execute(&aci_host);
        led_set(false);
    }
}

/* ------------------------------------------------------------------------ */
/* CPU bus                                                                  */
/* ------------------------------------------------------------------------ */
static uint8_t __not_in_flash_func(special_read)(uint16_t addr)
{
    switch (kind[addr >> 8]) {
    case K_PIA: return pia_read(addr);
    case K_EXT: return ext_bus_read(addr);
    default:    return aci_read(addr);
    }
}

static void __not_in_flash_func(special_write)(uint16_t addr, uint8_t v)
{
    switch (kind[addr >> 8]) {
    case K_PIA: pia_write(addr, v);     break;
    case K_EXT: ext_bus_write(addr, v); break;
    default:    aci_write(addr, v);     break;
    }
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

/* Interrupt inputs (see ext_bus.h). A test may pre-define CPU_IRQ_POLL / CPU_NMI_POLL. */
#if EXT_BUS_ENABLE && EXT_IRQ
#  if EXT_PIN_NMI >= 0 && !defined(CPU_NMI_POLL)
#    define CPU_NMI_POLL()  ext_bus_nmi_edge()
#  endif
#  if EXT_PIN_IRQ >= 0 && !defined(CPU_IRQ_POLL)
#    define CPU_IRQ_POLL()  (!gpio_get(EXT_PIN_IRQ) && ext_bus_irq_confirm())
#  endif
#endif
#include "cpu6502.h"

/* ------------------------------------------------------------------------ */
static void machine_reset(void)
{
    memset(&pia, 0, sizeof pia);         /* RESET also clears the PIA registers */
    last_in = 0;
    reset_req = false;
    ext_bus_reset();                     /* /RES to the external peripherals */
    cpu_reset();                         /* RAM contents are left alone, as on hardware */
}

int main(void)
{
#if SYS_CLOCK_KHZ
    /* Overclock first, before USB / SPI / PIO are set up. Everything that depends on
     * clk_sys (SD baud rate, PIO dividers in ext_bus.c) reads the real value at init.
     * Tape timing uses the 1 MHz timer and USB/ADC use the 48 MHz PLL: unaffected. */
    vreg_set_voltage(SYS_VREG);
    sleep_ms(2);
    set_sys_clock_khz(SYS_CLOCK_KHZ, false);    /* false: stay at the stock clock if no PLL setting exists */
#endif
    stdio_init_all();
    ext_bus_init(CPU_HZ);                /* PHI2 starts here and never stops */
    led_init();
    led_flash(LED_FLASHES_BOOT);         /* power-up: sign of life even with no terminal */
    map_init();

    while (!stdio_usb_connected()) sleep_ms(20);
    sleep_ms(300);                       /* let the terminal settle */

    out_str("\r\nAPPLE-1 ON PICO " APP_VERSION "   (CTRL-] = RESET)\r\n");

    led_set(true);
    rom_loading = true;
    int loaded = aci_autoload(&aci_host);
    rom_loading = false;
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
