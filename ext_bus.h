/* ext_bus.h - external 6502-style bus (multiplexed AD0-7 + 74AHCT573 x2 +
 * 74LVC4245A) driven by PIO, with a free-running PHI2 locked to the emulated
 * CPU clock.  See EXT_BUS.md for the wiring and timing.
 *
 * The emulated CPU stays the bus master: an access to a page mapped K_EXT in
 * main.c becomes one real bus cycle on this bus.                           */
#ifndef EXT_BUS_H
#define EXT_BUS_H
#include <stdint.h>
#include <stdbool.h>

/* cmake -DEXT_BUS=OFF builds exactly the old emulator (windows are RAM again) */
#ifndef EXT_BUS_ENABLE
#define EXT_BUS_ENABLE 1
#endif

/* ---- pin map. The ext_bus.pio program assumes this ORDER (static-asserted in
 * ext_bus.c): AD0-7 contiguous, then ALE_LO, ALE_HI, /OE, R/W, PHI2.  Slide
 * the whole block by changing EXT_PIN_AD0 and the .define in ext_bus.pio.   */
#define EXT_PIN_AD0      2     /* GP2-GP9   AD0-AD7                          */
#define EXT_PIN_ALE_LO   10    /* GP10      74AHCT573 #1 LE  (A0-A7)         */
#define EXT_PIN_ALE_HI   11    /* GP11      74AHCT573 #2 LE  (A8-A15)        */
#define EXT_PIN_OE       12    /* GP12      74LVC4245A /OE (high = isolated) */
#define EXT_PIN_RW       13    /* GP13      R/W, also 4245 DIR (high = read) */
#define EXT_PIN_PHI2     14    /* GP14      PHI2                             */
#ifndef EXT_PIN_RESET
#define EXT_PIN_RESET    15    /* GP15      /RES to peripherals, active low; -1 = unused */
#endif

/* Interrupt inputs for the emulated 6502 (EXT_IRQ=0 or a pin of -1 disables). Both are
 * ACTIVE LOW and 3.3 V ONLY: put a 5 V-tolerant buffer (e.g. 74LVC1G17 at 3.3 V) between a
 * 5 V open-drain IRQ/NMI line and the pin. Internal pull-ups are enabled so an unconnected
 * pin reads "not asserted". NMI is edge triggered (falling edge, latched in hardware). */
#ifndef EXT_IRQ
#define EXT_IRQ          1
#endif
#ifndef EXT_PIN_IRQ
#define EXT_PIN_IRQ      22    /* GP22      /IRQ in (level)                  */
#endif
#ifndef EXT_PIN_NMI
#define EXT_PIN_NMI      21    /* GP21      /NMI in (falling edge)           */
#endif
#ifndef EXT_IRQ_SETTLE_PERIODS
#define EXT_IRQ_SETTLE_PERIODS 3  /* PHI2 periods to wait before believing a low /IRQ */
#endif

#ifndef EXT_BUS_PIO
#define EXT_BUS_PIO      pio0  /* needs 2 state machines + 30 instructions   */
#endif
#ifndef EXT_SAMPLE_NS
#define EXT_SAMPLE_NS    380   /* read data is sampled this long after PHI2 rises */
#endif
#ifndef EXT_RESET_US
#define EXT_RESET_US     2000  /* /RES pulse width                           */
#endif

#if EXT_BUS_ENABLE
/* Start PHI2 at phi2_hz and the bus engine. Returns false if PIO resources
 * are not available (the bus then reads $FF and ignores writes). */
bool    ext_bus_init(uint32_t phi2_hz);
void    ext_bus_reset(void);                    /* pulse /RES (after draining writes) */
uint8_t ext_bus_read(uint16_t addr);            /* blocks ~1-2 us                     */
void    ext_bus_write(uint16_t addr, uint8_t v);/* posted: returns once queued        */
uint32_t ext_bus_timeouts(void);                /* reads that never completed         */
void    ext_bus_sync(void);                     /* wait until posted writes have reached the bus */
bool    ext_bus_nmi_edge(void);                 /* true once per falling edge on EXT_PIN_NMI     */
bool    ext_bus_irq_confirm(void);              /* /IRQ read low: drain, settle, re-check        */
#else
static inline bool    ext_bus_init(uint32_t hz)               { (void)hz; return false; }
static inline void    ext_bus_reset(void)                     { }
static inline uint8_t ext_bus_read(uint16_t a)                { (void)a; return 0xFF; }
static inline void    ext_bus_write(uint16_t a, uint8_t v)    { (void)a; (void)v; }
static inline uint32_t ext_bus_timeouts(void)                 { return 0; }
static inline void    ext_bus_sync(void)                      { }
static inline bool    ext_bus_nmi_edge(void)                  { return false; }
static inline bool    ext_bus_irq_confirm(void)               { return false; }
#endif
#endif
