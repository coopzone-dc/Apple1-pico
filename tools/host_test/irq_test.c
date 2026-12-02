/* Host-side test of the IRQ / NMI support: the real cpu6502.h interrupt entry, the real
 * ext_bus.c drain-and-recheck logic, and a model of an IRQ-raising device with realistic timing.
 *   -DNAIVE  uses the naive "just read the pin" IRQ poll, to show the stale-level race is real. */
#include "ext_bus.h"
#ifdef NAIVE
#define CPU_IRQ_POLL() (!gpio_get(EXT_PIN_IRQ))
#endif
#define main app_main
#include "main.c"
#undef main
#include "ext_bus.c"

void aci_execute(const aci_host_t*h){(void)h;}
int  aci_autoload(const aci_host_t*h){(void)h;return 0;}

static uint64_t now_ns;
static int src_asserted, released; static uint64_t release_ns, write_done_ns;
static uint32_t last_wait_us;
#define DEV 0xC200

static void tick(void)            { now_ns += 300; }                    /* ~one instruction of real time */
static void waited(uint32_t us)   { last_wait_us = us; now_ns += (uint64_t)us * 1000; }
static int  tx_empty(void)        { if (now_ns < write_done_ns) { now_ns += 100; return 0; } return 1; }
static int  line_low(void)        { return src_asserted || (released && now_ns < release_ns); }
static int  pin_level(uint pin)   { return pin == EXT_PIN_IRQ ? !line_low() : 1; }
static void on_put(uint32_t w)    /* a bus request reaches the PIO */
{
    unsigned a = ((w >> 2) & 0xFF) | (((w >> 10) & 0xFF) << 8); int wr = (w >> 1) & 1;
    if (a != DEV) return;
    uint64_t t_acc;
    if (wr) { t_acc = now_ns + 1500; write_done_ns = t_acc; }          /* posted: reaches the device later */
    else    { now_ns += 1500; t_acc = now_ns; }                        /* read blocks ~1.5 us             */
    if (src_asserted) { src_asserted = 0; released = 1; release_ns = t_acc + 800; }  /* only the access that clears it arms the release */
}

static int fails;
#define CHECK(c) do{ if(!(c)){ printf("  FAIL line %d: %s\n", __LINE__, #c); fails++; } }while(0)
static void poke(uint16_t a, const uint8_t *b, int n) { for (int i = 0; i < n; i++) mem[a + i] = b[i]; }
static void setup(uint16_t pc, uint8_t p)
{
    memset(&mem[0x0000], 0, 0x200);   /* zero page + stack only: keep the test programs */
    cpu.pc = pc; cpu.sp = 0xFD; cpu.p = p | F_U; cpu.a = cpu.x = cpu.y = 0;
    src_asserted = released = 0; release_ns = write_done_ns = 0; now_ns = 1000;
    stub_gpio_events[EXT_PIN_NMI] = 0;
}

int main(void)
{
    map_init(); ext_bus_init(CPU_HZ);
    stub_gpio_get_hook = pin_level; stub_tick_hook = tick; stub_wait_hook = waited; stub_tx_empty_hook = tx_empty; stub_put_hook = on_put;
    /* vectors live in the ROM page: IRQ -> $0400, NMI -> $0500 */
    mem[0xFFFE] = 0x00; mem[0xFFFF] = 0x04; mem[0xFFFA] = 0x00; mem[0xFFFB] = 0x05;
    static const uint8_t main_loop[] = { 0x58, 0xEA, 0x4C, 0x01, 0x03 };           /* CLI; NOP; JMP $0301 */
    static const uint8_t isr_wr[]    = { 0xE6, 0x10, 0xA9, 0x00, 0x8D, 0x00, 0xC2, 0x40 }; /* INC $10; LDA #0; STA $C200; RTI */
    static const uint8_t isr_rd[]    = { 0xE6, 0x10, 0xAD, 0x00, 0xC2, 0x40 };            /* INC $10; LDA $C200; RTI */
    static const uint8_t isr_stuck[] = { 0xE6, 0x10, 0x40 };                              /* INC $10; RTI */
    static const uint8_t nmi_isr[]   = { 0xE6, 0x11, 0x40 };                              /* INC $11; RTI */
#if defined(NAIVE)
    printf("NAIVE poll (expect the stale-level race to show up)\n");
#else
    printf("EXT_IRQ=%d\n", EXT_IRQ);
#endif
    poke(0x0300, main_loop, 5); poke(0x0500, nmi_isr, 3);

#if !EXT_IRQ
    poke(0x0400, isr_stuck, 3); setup(0x0300, F_I); src_asserted = 1; stub_gpio_events[EXT_PIN_NMI] = GPIO_IRQ_EDGE_FALL;
    cpu_run(500); CHECK(mem[0x10] == 0 && mem[0x11] == 0);                          /* interrupts compiled out */
    printf(fails ? "  => %d FAILURES\n" : "  => all checks passed\n", fails); return fails != 0;
#endif

#ifndef NAIVE
    /* ---- settle time derived from the PHI2 rate: 3 periods = 3 us at 1.022727 MHz */
    CHECK(settle_us == 3);
#endif

    /* ---- IRQ masked by I, then enabled by CLI */
    poke(0x0400, isr_stuck, 3);
    setup(0x0301, F_I); src_asserted = 1; cpu_run(200);
    CHECK(mem[0x10] == 0);                                                         /* I set: never taken */
    setup(0x0300, F_I); src_asserted = 1; cpu_run(200);
    CHECK(mem[0x10] > 5);                                                          /* CLI executes, then taken */

    /* ---- entry cost, stack contents, flags */
    setup(0x0302, 0); src_asserted = 1;
    uint32_t c = cpu_run(1);
    CHECK(c == 7); CHECK(cpu.pc == 0x0400); CHECK(cpu.sp == 0xFA); CHECK(cpu.p & F_I);
    CHECK(mem[0x01FD] == 0x03 && mem[0x01FC] == 0x02);                             /* return address */
    CHECK(!(mem[0x01FB] & F_B)); CHECK(mem[0x01FB] & F_U); CHECK(!(mem[0x01FB] & F_I)); /* B clear, old I (clear) saved */

    /* ---- level sensitive: a source that is never cleared re-enters after every RTI */
    setup(0x0300, F_I); src_asserted = 1; cpu_run(2000);
    int n = mem[0x10]; CHECK(n > 50);
    src_asserted = 0; released = 0; cpu_run(200); int n2 = mem[0x10]; cpu_run(500);
    CHECK(mem[0x10] == n2);                                                         /* line high: no more entries */

    /* ---- the stale-level race: handler clears the source with a POSTED WRITE */
    poke(0x0400, isr_wr, 8);
    setup(0x0300, F_I); src_asserted = 1; cpu_run(3000);
#ifdef NAIVE
    CHECK(mem[0x10] >= 2);                                                          /* naive poll re-enters spuriously */
    printf("  naive poll: handler ran %d times for ONE interrupt (race reproduced)\n", mem[0x10]);
#else
    CHECK(mem[0x10] == 1); printf("  posted-write clear: handler ran %d time(s)\n", mem[0x10]);
#endif
    /* ---- same with a READ that clears the source */
    poke(0x0400, isr_rd, 6);
    setup(0x0300, F_I); src_asserted = 1; cpu_run(3000);
#ifdef NAIVE
    CHECK(mem[0x10] >= 2);
#else
    CHECK(mem[0x10] == 1); printf("  read clear:         handler ran %d time(s)\n", mem[0x10]);
#endif

#ifndef NAIVE
    /* ---- NMI: edge latched while 'asleep', not maskable, 7 cycles, I set, not re-taken */
    setup(0x0301, F_I); stub_gpio_events[EXT_PIN_NMI] = GPIO_IRQ_EDGE_FALL;          /* pulse during the idle wait */
    c = cpu_run(1);
    CHECK(c == 7); CHECK(cpu.pc == 0x0500); CHECK(cpu.p & F_I); CHECK(cpu.sp == 0xFA);
    CHECK(mem[0x01FB] & F_I); CHECK(!(mem[0x01FB] & F_B));                           /* saved P still had I set */
    cpu_run(100); CHECK(mem[0x11] == 1);                                              /* one edge, one entry */
    stub_gpio_events[EXT_PIN_NMI] = GPIO_IRQ_EDGE_FALL; cpu_run(100); CHECK(mem[0x11] == 2);
    /* ---- NMI beats IRQ when both are pending and I = 0 */
    poke(0x0400, isr_stuck, 3);
    setup(0x0302, 0); src_asserted = 1; stub_gpio_events[EXT_PIN_NMI] = GPIO_IRQ_EDGE_FALL;
    cpu_run(1); CHECK(cpu.pc == 0x0500);
    /* ---- reset clears a pending NMI edge */
    stub_gpio_events[EXT_PIN_NMI] = GPIO_IRQ_EDGE_FALL; ext_bus_reset();
    CHECK(!(stub_gpio_events[EXT_PIN_NMI] & GPIO_IRQ_EDGE_FALL));
#endif
    printf(fails ? "  => %d FAILURES\n" : "  => all checks passed\n", fails);
    return fails != 0;
}
