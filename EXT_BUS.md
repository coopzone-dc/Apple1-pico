# External bus and interrupts (GP2-GP15, GP21, GP22)

The emulated 6502 stays the bus master. Accesses to **$8000-$BFFF**, **$C200-$CFFF** and
**$D100-$DFFF** become real bus cycles; everything else is unchanged. Internal RAM is then
$0000-$7FFF plus $E000-$FEFF. Tape SAVE/LOAD/AUTO also reach these windows, so external RAM
can be saved/loaded (a 16 KB AUTO load takes ~16 ms; saving it ~33 ms).

Build switches (`cmake -D<name>=ON|OFF`, all default ON):

| Switch | OFF means |
|---|---|
| `EXT_BUS` | original emulator: no PIO use, all three windows are RAM again (also removes IRQ/NMI) |
| `EXT_IRQ` | no IRQ/NMI inputs; GP21/GP22 are not touched |
| `EXT_WIN_8000` | $8000-$BFFF stays internal RAM (the other two windows stay external) |
| `AUTO_ROM_OVERWRITE` | boot-time AUTO images cannot replace ROM pages (see below) |

## Replacing the Woz Monitor / cassette ROM from the SD card

With `AUTO_ROM_OVERWRITE` on, an AUTO image may cover the ROM pages ($FF00 monitor, $C100 ACI ROM).
Only the power-up autoload can do this (the CPU and the `*` prompt R command still cannot write ROM).
`FF00.FFFFW WOZMON.DAT AUTO` at the `*` prompt saves the built-in monitor + a `.MAP` (AUTO, FF00.FFFF);
replace `WOZMON.DAT` with your own image. The reset vector is read after autoload, so the new
monitor's $FFFC/$FFFD is used, and Ctrl-] does not restore the built-in one. No card / no file =
built-in monitor. A broken image: delete its `.MAP` on the card. If several AUTO files overlap,
the one the card lists last wins.

## Pins and parts

Parts: one **74LVC4245A** (data bus level shifter), two **74AHCT373** (address latches), one **74AHCT125**
(quad buffer to 5 V for the control signals) and, for the interrupt inputs, a **74LVC2G17** (or two 74LVC1G17).
`ext_bus_wiring.xlsx` has the same connections as a spreadsheet, one sheet per chip.

| GPIO | Signal | Goes to |
|---|---|---|
| 2-9 | AD0-AD7 | 74LVC4245A B1-B8 **and** D0-D7 of both 74AHCT373 (three loads per net) |
| 10 | ALE_LO | 373 #1 LE (A0-A7) |
| 11 | ALE_HI | 373 #2 LE (A8-A15) |
| 12 | /OE | 74AHCT125 gate 1, whose output drives the 4245 /OE (high = isolated) and the select gating |
| 13 | R/W | 74AHCT125 gate 2, whose output drives the 4245 DIR **and** R/W of the peripherals (high = read) |
| 14 | PHI2 | 74AHCT125 gate 3, whose output goes to the peripherals' PHI2 and the select gating |
| 15 | /RES | 74AHCT125 gate 4, whose output goes to the peripherals' /RES, pulsed 2 ms on boot and Ctrl-] (`EXT_PIN_RESET=-1` to disable) |
| 21 | /NMI in | 3.3 V buffer output, falling edge (see Interrupts); `EXT_PIN_NMI=-1` to disable |
| 22 | /IRQ in | 3.3 V buffer output, active-low level (see Interrupts); `EXT_PIN_IRQ=-1` to disable |

GP0 (tape out), GP26 (tape in), GP16-19 (SD) and GP25 (LED) are untouched; GP17 stays the SD chip select.

**74AHCT373 (x2)**, standard 20-pin pinout: D0-D7 are pins 3, 4, 7, 8, 13, 14, 17, 18 (to AD0-AD7); LE is pin 11
(GP10 for #1, GP11 for #2); /OE (pin 1) to ground; VCC (pin 20) 5 V; GND (pin 10). The latched outputs Q0-Q7 are
pins 2, 5, 6, 9, 12, 15, 16, 19: #1 gives A0-A7, #2 gives A8-A15 (keep the bit order: AD0 ends up on A0).

**74AHCT125**, standard 14-pin pinout: gate 1 in pin 2 / out pin 3, gate 2 in 5 / out 6, gate 3 in 9 / out 8,
gate 4 in 12 / out 11. The four output enables (pins 1, 4, 10, 13) go to **ground** so every gate is always on;
VCC (pin 14) 5 V, GND (pin 7). It does not invert, so every signal keeps its polarity.

**74LVC4245A**: A1-A8 to the peripherals' D0-D7 (A1 = D0, 5 V side, VCCA = 5 V); B1-B8 to GP2-GP9 (3.3 V side,
VCCB = 3V3). Take the pin numbers for your package from the datasheet. Function table:

| /OE | DIR | Operation | Used for |
|---|---|---|---|
| L | L | B data to A bus | write (Pico to peripherals) |
| L | H | A data to B bus | read (peripherals to Pico) |
| H | X | Isolation | address phases and idle |

The 373 and 125 pin numbers above are the standard pinouts, not read from a datasheet by the author: check them
against your package before laying out a board.

## Hardware rules that matter

1. **Gate every select with PHI2 *and* /OE-low** (use the buffered signals from the 125). Between the two ALE
   pulses the address is briefly new-low/old-high, and between transactions the last address and R/W
   stay latched while PHI2 keeps running. A decode of the address alone would give phantom
   cycles (reads clear VIA/ACIA flags). /OE low only occurs inside a real cycle, so
   `CS = decode AND PHI2 AND /OE-low` (e.g. 74AHCT138 with G1=PHI2, /G2A=/OE). Same for RAM
   /WE (R/W low) and /OE (R/W high). PHI2 itself goes straight to the peripherals'
   clock pins, so VIA timers keep counting.
2. **Drive DIR and /OE of the 4245 from the 74AHCT125, not straight from the Pico.** The 4245 datasheet says its
   control circuitry (DIR, /OE) is powered by VCCA, i.e. the 5 V rail, so a 3.3 V logic high may not register.
   The same goes for R/W, PHI2 and /RES to the 5 V peripherals: Pico outputs are 3.3 V and are not 5 V tolerant.
3. **Keep the 4245 isolated while the Pico boots.** Until the firmware runs, GP12 is not driven, so it floats and
   the 4245 could be enabled at random. Put a 4.7 kohm pull-up to 3V3 on the GP12 net at the 125 input. GP15 (/RES)
   is undriven at that time as well; if you want the peripherals held in reset until the firmware releases /RES,
   add a pull-down (e.g. 10 kohm) on that net. If the peripherals' reset line also has a push-button or RC network,
   add a series resistor after the 125 gate or use an open-collector driver so the buffer does not fight it.
4. External pull-ups/pull-downs on AD0-7 and the 5 V data bus. On Pico 2 (RP2350) don't rely
   on internal pull-downs (erratum RP2350-E9).
5. Decoupling (100 nF) at every chip; optional 33 R in series on ALE_LO/ALE_HI.

## Timing (from a cycle-level simulation of ext_bus.pio, `tools/`; NOT yet measured on hardware)

PHI2 = sysclk / (16 x divider): 1.0227 MHz (error < 0.1 %), 50 % duty, +/-4-5 ns jitter,
generated by its own state machine so CPU/USB/SD activity cannot disturb it.
Each bus cycle starts at a PHI2 fall:

| | 125 MHz (Pico stock) | 150 MHz (Pico 2 stock) | 200 MHz (default build) |
|---|---|---|---|
| address stable before PHI2 rise | >= 200 ns | >= 200 ns | >= 200 ns |
| R/W stable before PHI2 rise | >= 168 ns | >= 167 ns | >= 170 ns |
| ALE pulse width | 32 ns | 27 ns | 30 ns |
| /OE (data) held after PHI2 fall | >= 40 ns | >= 33 ns | >= 30 ns |
| read sampled after PHI2 rise (PHI2 high = 489 ns) | 384-392 ns | 380-393 ns | 375-390 ns |

Tune the read sample point with `-DEXT_SAMPLE_NS=` (default 380; slow parts need >= their tACC).
The simulator also fails (as it should) on: address phase overrun, bus contention, R/W change
while the 4245 is enabled, ALE change during PHI2 high, early/late sampling.

## Interrupts (/IRQ on GP22, /NMI on GP21)

The emulated 6502 now takes real interrupts: between instructions, NMI first (not maskable), then IRQ if
the I flag is clear. Either takes 7 cycles, pushes PC and P (B clear), sets I, and vectors through
$FFFA (NMI) or $FFFE (IRQ). `RTI`, `SEI`, `CLI` already worked.

**Wiring.** Both inputs are 3.3 V only and active low. 65xx IRQ/NMI lines are open-drain wired-OR with a
pull-up to 5 V (3.3-4.7 kohm), so put a 5 V-tolerant buffer powered from 3.3 V between that line and the
pin: a dual 74LVC2G17 (or two 74LVC1G17) is fine; it does not invert, so low still means asserted. Take its
pin numbers from the datasheet. Do not use the 74AHCT125 for this (it shifts the wrong way). The Pico's internal pull-ups are on, so an unconnected input
reads "not asserted".

**Behaviour.**
* IRQ is level sensitive. A handler that does not clear its source is re-entered after every RTI, as on hardware.
* NMI is edge triggered (falling edge) and the edge is latched by the GPIO block itself, so a short pulse
  while the emulator is idle between slices is not lost. Reset clears a pending edge.
* **Vectors live in the monitor ROM page.** The stock Woz Monitor has IRQ = $0000 and NMI = $0F00. Nothing
  happens at boot because I is set after reset, but a program that executes CLI with a source asserted would
  jump to $0000. To use interrupts load a monitor image with real vectors (AUTO image over $FF00, see above).
* **Latency is up to ~1 ms.** The emulator runs a 1000-cycle slice (~1 ms of emulated time) in a burst and
  then sleeps until real time catches up; a line asserted during the sleep is taken at the start of the next
  slice. Fine for keyboards, UARTs and slow timers, not for tight timing.
* **Stale-level protection.** The emulator is much faster than a real 6502, so after a handler's last access
  to its device the pin can still read the old low level (writes are posted; the device and the pull-up also
  need ~1 us). Whenever /IRQ reads low with I = 0 the emulator therefore waits for queued writes to finish
  plus `EXT_IRQ_SETTLE_PERIODS` (3) PHI2 periods, then looks again before taking the interrupt. This only
  costs time at the moment an interrupt is accepted. In the host test the naive "just read the pin" version
  re-entered the handler 3 times for one interrupt; this one runs it once (`tools/host_test`, `-DNAIVE`).
  Raise `EXT_IRQ_SETTLE_PERIODS` if your device or line is slow to release.

## Overclocking (`-DSYS_CLOCK_KHZ=200000`, the default; `0` = stock clock)

`main()` raises the core voltage to 1.15 V (`SYS_VREG`) and sets the system clock before anything else
is initialised. The SD baud rate and all PIO dividers are computed from the real clock at start-up, so
nothing else needs changing. Tape timing (1 MHz timer), USB and the ADC (48 MHz PLL) are unaffected.
If no PLL setting exists the stock clock is kept.

What it does and does not buy (from the simulation): the bus timings above are set by the PIO instruction
slots (fixed 16 ns), not by the system clock, so overclocking does **not** shorten them, and the data hold
after PHI2 falls actually shrinks a little (40 -> 30 ns; add the buffer delays and it is still fine for
65xx parts). It does give the ARM core more headroom: a dependent read can be re-issued within ~150 ns
and still be back-to-back, which is 19 CPU cycles at 125 MHz but 30 at 200 MHz.
It is out of spec for both chips: if you see crashes, hangs or SD errors, try `SYS_VREG=VREG_VOLTAGE_1_20`
or a lower `SYS_CLOCK_KHZ`; on an RP2040 whose flash is unhappy at 100 MHz (sysclk/2) the usual fix is
`PICO_FLASH_SPI_CLKDIV=4` for the boot stage.

## Behaviour to expect

* One bus cycle per PHI2 period at most. Writes are posted (4-deep FIFO) and run back-to-back
  at 1 per us. A read blocks the emulator ~1-2 us; dependent reads therefore run about
  1 per 2 us. The throttle absorbs this for data/I/O access.
* Code *executing* from the windows (instruction fetches) runs at roughly half speed. That
  matters most for $8000-$BFFF, the natural place for external program RAM. Peripherals and
  data access are unaffected.
* "In sync": PHI2 and the emulation clock come from the same crystal, so they are frequency
  locked, and each access rides the next PHI2 slot. The emulation is not phase-locked to PHI2
  per cycle (it runs ahead in 1000-cycle slices and is throttled), so an access can land up to
  ~2 us after its emulated cycle.
* Interrupts: see *Interrupts* above. GP15 is the /RES output.
* If PHI2 is missing a read times out after ~1.5 ms and returns $FF (`ext_bus_timeouts()`).

## Bring-up

1. Scope GP14: 1.0227 MHz square wave right after boot. Before the firmware starts, check that GP12 (/OE) sits high.
2. With nothing else connected, scope GP10/11/12 while typing `C200: 55` then `C200.C200`
   in Wozmon: you should see ALE_LO, ALE_HI pulses while PHI2 is low, then /OE low during PHI2 high.
3. Add RAM on the bus (gated as in rule 1) and read back.

## Testing without hardware

```bash
bash tools/host_test/run.sh                       # memory map and interrupts (incl. the stale-/IRQ race)
cd tools && python3 test_ext_bus.py 200000000     # PIO bus timing simulation at 200 MHz
cd tools && python3 mutate_ext_bus.py             # deliberately broken PIO variants: the simulator must flag each one
```

None of this replaces a scope on the real bus: the timing table above comes from the simulation.
