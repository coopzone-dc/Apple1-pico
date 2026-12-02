/* Host-side test of main.c's memory map / ROM-overwrite logic (SDK stubbed). */
#define main app_main
#include "main.c"
#undef main
#include <assert.h>

static int ext_w_n, ext_r_n; static uint16_t ext_w_a; static uint8_t ext_w_v;
#if EXT_BUS_ENABLE
bool ext_bus_init(uint32_t h){(void)h;return true;}
void ext_bus_reset(void){}
uint8_t ext_bus_read(uint16_t a){ext_r_n++; return (uint8_t)(a ^ 0x5A);}
void ext_bus_write(uint16_t a,uint8_t v){ext_w_n++; ext_w_a=a; ext_w_v=v;}
uint32_t ext_bus_timeouts(void){return 0;}
void ext_bus_sync(void){}
bool ext_bus_nmi_edge(void){return false;}
bool ext_bus_irq_confirm(void){return false;}
#endif
void aci_execute(const aci_host_t*h){(void)h;}
int  aci_autoload(const aci_host_t*h){(void)h;return 0;}

static int fails;
#define CHECK(c) do{ if(!(c)){ printf("  FAIL line %d: %s\n", __LINE__, #c); fails++; } }while(0)

int main(void){
    map_init();
    int ext = EXT_BUS_ENABLE, w8 = EXT_BUS_ENABLE && EXT_WIN_8000, rw = AUTO_ROM_OVERWRITE;
    printf("EXT_BUS=%d EXT_WIN_8000=%d AUTO_ROM_OVERWRITE=%d\n", EXT_BUS_ENABLE, EXT_WIN_8000, AUTO_ROM_OVERWRITE);

    /* ---- page map */
    for (int p = 0x00; p < 0x80; p++) CHECK(kind[p] == K_RAM);
    for (int p = 0x80; p <= 0xBF; p++) CHECK(kind[p] == (w8 ? K_EXT : K_RAM));
    CHECK(kind[0xC0] == K_ACI); CHECK(kind[0xC1] == K_ROM); CHECK(kind[0xD0] == K_PIA);
    for (int p = 0xC2; p <= 0xCF; p++) CHECK(kind[p] == (ext ? K_EXT : K_RAM));
    for (int p = 0xD1; p <= 0xDF; p++) CHECK(kind[p] == (ext ? K_EXT : K_RAM));
    for (int p = 0xE0; p <= 0xFE; p++) CHECK(kind[p] == K_RAM);
    CHECK(kind[0xFF] == K_ROM);
    CHECK(memcmp(&mem[0xFF00], wozmon_rom, 256) == 0);       /* built-in monitor present */

    /* ---- CPU-side access routing */
    ext_w_n = ext_r_n = 0;
    bus_write(0x8123, 0x11); bus_write(0xBFFF, 0x22);
    CHECK(ext_w_n == (w8 ? 2 : 0)); CHECK(mem[0x8123] == (w8 ? 0 : 0x11));
    uint8_t r = bus_read(0x9000);
    if (w8) { CHECK(r == (uint8_t)(0x9000 ^ 0x5A)); CHECK(ext_r_n == 1); } else CHECK(ext_r_n == 0);
    bus_write(0x7FFF, 0x33); CHECK(mem[0x7FFF] == 0x33);      /* last internal RAM byte */

    /* ---- the CPU can never write ROM, even while rom_loading */
    rom_loading = true;
    uint8_t before = mem[0xFF00]; bus_write(0xFF00, (uint8_t)~before); CHECK(mem[0xFF00] == before);
    rom_loading = false;

    /* ---- tape/AUTO writes (aci_host.write) */
    uint8_t m0 = mem[0xFF10], c0 = mem[0xC110];
    aci_host.write(0xFF10, (uint8_t)~m0);                      /* runtime load: ROM protected */
    CHECK(mem[0xFF10] == m0);
    aci_host.write(0xC110, (uint8_t)~c0); CHECK(mem[0xC110] == c0);
    rom_loading = true;                                        /* boot-time AUTO */
    aci_host.write(0xFF10, (uint8_t)~m0);
    CHECK(mem[0xFF10] == (rw ? (uint8_t)~m0 : m0));
    aci_host.write(0xC110, (uint8_t)~c0);
    CHECK(mem[0xC110] == (rw ? (uint8_t)~c0 : c0));
    uint8_t pia0 = mem[0xD010]; aci_host.write(0xD010, 0x77); CHECK(mem[0xD010] == pia0);   /* PIA never */
    uint8_t aci0 = mem[0xC000]; aci_host.write(0xC000, 0x00);  CHECK(mem[0xC000] == aci0);   /* ACI I/O never */
    rom_loading = false;
    aci_host.write(0xFF10, m0);                                /* (no effect; ROM again protected) */
    CHECK(mem[0xFF10] == (rw ? (uint8_t)~m0 : m0));

    /* ---- end-to-end: autoload a replacement monitor, then reset uses ITS vector */
    map_init(); rom_loading = true;
    for (int i = 0; i < 256; i++) aci_host.write(0xFF00 + i, 0xEA);   /* NOPs */
    aci_host.write(0xFFFC, 0x00); aci_host.write(0xFFFD, 0x03);       /* reset vector -> $0300 */
    rom_loading = false;
    machine_reset();
    CHECK(cpu.pc == (rw ? 0x0300 : (wozmon_rom[0xFC] | (wozmon_rom[0xFD] << 8))));
    /* reset must not restore the built-in ROM (image survives Ctrl-]) */
    machine_reset(); CHECK(cpu.pc == (rw ? 0x0300 : (wozmon_rom[0xFC] | (wozmon_rom[0xFD] << 8))));

    /* ---- fallback: no AUTO file -> original monitor + vector */
    map_init(); machine_reset();
    CHECK(cpu.pc == (wozmon_rom[0xFC] | (wozmon_rom[0xFD] << 8)));

    printf(fails ? "  => %d FAILURES\n" : "  => all checks passed\n", fails);
    return fails != 0;
}
