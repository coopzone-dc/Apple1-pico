# Apple-1 Emulator for Raspberry Pi Pico / Pico 2 (`apple1_pico`)

This is one of four projects for the pico,  RunCPM, RC2040 and RC2040-ROMWBW are the others, sof far. They all use the same PCB so you can switch between them by just uploading the .uf2 file for the one you want.

An Apple-1 computer emulator running on the **Raspberry Pi Pico (RP2040)** and **Raspberry Pi Pico 2 (RP2350)**, featuring cycle-accurate 1.023 MHz 6502 CPU throttling, USB CDC serial console I/O, unified SD-card tape & boot image loading, and real-time audio cassette interface support.

Optional extras, each of which can be switched off at build time (see [Building & Flashing](#2-building--flashing)):

* an **external 6502-style bus** on GP2-GP15 so the emulated CPU can talk to real RAM and peripherals, with a free-running **PHI2** at the emulated clock rate (see [EXT_BUS.md](EXT_BUS.md));
* **IRQ and NMI** inputs for the emulated 6502 (GP22 / GP21);
* **boot-time replacement of the Woz Monitor** (or the cassette ROM) from an image on the SD card;
* an optional **200 MHz overclock**.

---

## 1. Hardware Setup & Pinout

The emulator uses the Pico's **USB port** as the terminal (keyboard and display) and **SPI0** for an optional microSD card module, plus two GPIO pins for physical cassette tape I/O.

| Peripheral | Function | Raspberry Pi Pico Pin | Notes |
| :--- | :--- | :--- | :--- |
| **USB CDC** | Keyboard & Display | Micro-USB / USB-C | 115200 baud (any baud works over USB CDC) |
| **SD Card** | `MISO` | `GP16` (Pin 21) | SPI0 RX |
| **SD Card** | `CS` (`SS`) | `GP17` (Pin 22) | SPI0 CSn |
| **SD Card** | `SCK` | `GP18` (Pin 24) | SPI0 SCK |
| **SD Card** | `MOSI` | `GP19` (Pin 25) | SPI0 TX |
| **Cassette** | Audio Out (`W`) | `GP0` (Pin 1) | 1000/2000 Hz FSK output (see [CASSETTE.md](CASSETTE.md)) |
| **Cassette** | Audio In (`R`) | `GP26` / `ADC0` (Pin 31) | 1.65 V DC-biased audio input |
| **Status LED** | Activity Indicator | On-board LED (`GP25`) | Flashes on boot/reset; lit during SD/tape I/O |

### Optional external bus and interrupt pins (build option `EXT_BUS`)

| GPIO | Signal | Function |
| :--- | :--- | :--- |
| `GP2`-`GP9` | `AD0`-`AD7` | Multiplexed address/data bus (74LVC4245A on the data side, two 74AHCT373 address latches) |
| `GP10` | `ALE_LO` | Latch enable for the low address byte (A0-A7) |
| `GP11` | `ALE_HI` | Latch enable for the high address byte (A8-A15) |
| `GP12` | `/OE` | 74LVC4245A output enable (high = isolated), through a 74AHCT125 buffer |
| `GP13` | `R/W` | Read/write, also the 74LVC4245A direction (high = read), through a 74AHCT125 buffer |
| `GP14` | `PHI2` | Free-running clock at the emulated CPU rate (1.0227 MHz), through a 74AHCT125 buffer |
| `GP15` | `/RES` | Reset to the external peripherals (pulsed 2 ms on boot and `Ctrl-]`) |
| `GP21` | `/NMI` in | Falling-edge NMI input, **3.3 V only** (`EXT_IRQ`) |
| `GP22` | `/IRQ` in | Active-low level IRQ input, **3.3 V only** (`EXT_IRQ`) |

These pins do not overlap the SD card, cassette or LED pins. See [EXT_BUS.md](EXT_BUS.md) for the wiring, timing and the 5 V level-shifting rules, and `ext_bus_wiring.xlsx` for a pin-by-pin connection list. Build with `-DEXT_BUS=OFF` to leave all of them untouched.

### SD Card Directory Layout
Just like the original Apple-1—where only the Woz Monitor resided in ROM and Integer BASIC was loaded from tape—all SD-card images live in a single unified `/apple1/tape/` folder. Format the microSD card as **FAT32** and place your files in the following structure:
```text
/
/apple1
       └── tape/
           ├── BASIC.DAT            # Apple-1 Integer BASIC binary image
           ├── BASIC.MAP            # Map file with "AUTO" + "E000.EFFF" (loaded at boot)
           ├── PROGRAM.DAT          # Saved binary tape images
           └── PROGRAM.MAP          # Memory range map ("0300.03FF", loaded on demand via *R; an optional "START 0300" line is shown after loading)
```
`apple1` is the default root folder. Choose another one at build time with `cmake -DAPPLE1_ROOT=myfolder ..` (a plain folder name, no slashes); all tape and autoloaded images then use `/myfolder/tape/`.

---

## 2. Building & Flashing

1. Ensure `PICO_SDK_PATH` is set in your environment and the FatFs submodule is present in `lib/no-OS-FatFS-SD-SDIO-SPI-RPi-Pico`.
2. Build for **Raspberry Pi Pico (RP2040)** or **Pico 2 (RP2350)**:
   ```bash
   mkdir build && cd build
   cmake ..                     # Add -DPICO_BOARD=pico2 for Raspberry Pi Pico 2
                                # Add -DAPPLE1_ROOT=name to use /name on the SD card instead of /apple1
   make -j4
   ```
3. Hold **BOOTSEL** while plugging in the Pico and copy `apple1.uf2` onto the `RPI-RP2` / `RP2350` mass-storage drive.

### Build options

Pass these to `cmake` as `-D<name>=<value>`.

| Option | Default | Effect |
| :--- | :--- | :--- |
| `EXT_BUS` | `ON` | External bus on GP2-GP15 and the three external memory windows. `OFF` gives the original emulator (those ranges are internal RAM again and no PIO is used). |
| `EXT_IRQ` | `ON` | IRQ (GP22) and NMI (GP21) inputs. Needs `EXT_BUS`. |
| `EXT_WIN_8000` | `ON` | Also map `$8000-$BFFF` to the external bus. `OFF` keeps it internal RAM. |
| `AUTO_ROM_OVERWRITE` | `ON` | A boot-time `AUTO` image may replace the ROM pages (e.g. a different Woz Monitor at `$FF00`). |
| `SYS_CLOCK_KHZ` | `200000` | System clock in kHz. **This is an overclock** on both chips (the core voltage is raised to 1.15 V). `0` keeps the SDK default (125 MHz Pico, 150 MHz Pico 2). |
| `APPLE1_ROOT` | `apple1` | Folder on the SD card. |
| `PICO_BOARD` | `pico` | Use `pico2` for the Pico 2. |

The defaults differ from the original project. To get the original behaviour back:

```bash
cmake -DEXT_BUS=OFF -DAUTO_ROM_OVERWRITE=OFF -DSYS_CLOCK_KHZ=0 ..
```

The PIO program is assembled by `pioasm` as part of the normal build (`pico_generate_pio_header`).

---

## 3. User Operating Guide

### Connecting a Serial Terminal
Open any serial terminal (PuTTY, Tera Term, `minicom`, `screen`, or `tio`) on the Pico's USB serial port. Because the emulator waits for a USB CDC host connection before booting, the welcome banner appears immediately once your terminal connects, along with a line for each `AUTO`-flagged tape image loaded into RAM:

```text
APPLE-1 ON PICO v3.0   (CTRL-] = RESET)
AUTOLOAD: BASIC.DAT (E000.EFFF)
```

* **Reset Key (`Ctrl-]`):** Acts as the Apple-1 hardware **RESET** button. Clears the 6821 PIA registers, resets the 6502 CPU through the reset vector at `$FFFC` (`$FF00`, the Woz Monitor, unless you loaded a different monitor), pulses `/RES` to any external peripherals, flashes the LED once, and preserves all RAM contents (including BASIC and any other autoloaded images). External RAM is not cleared either.
* **Uppercase Conversion:** Lowercase letters typed on a modern keyboard are automatically converted to uppercase to match the Apple-1's ASCII character set.
* **Backspace / Delete:** Both `Backspace` (`0x08`) and `DEL` (`0x7F`) map to the Apple-1 rubout character (`_`).

### Woz Monitor Quick Reference (`$FF00`)
Upon boot or reset, the Woz Monitor displays a `\` prompt:

| Command | Example | Description |
| :--- | :--- | :--- |
| `ADDR` | `FF00` | Examine a single byte at `$FF00` |
| `START.END` | `E000.E01F` | Dump memory range in hex |
| `ADDR: BYTE ...` | `0300: A9 41 20 EF FF 00` | Deposit bytes starting at `$0300` |
| `ADDR R` | `E000R` | Execute 6502 code starting at `$E000` (launches BASIC) |
| `C100R` | `C100R` | Enter the Apple Cassette Interface (`*` prompt; see `CASSETTE.md`) |

### Setting Up & Running Apple-1 Integer BASIC (`$E000`)
To load Integer BASIC automatically at boot:
1. Copy the 4,096-byte binary image to `/apple1/tape/BASIC.DAT` on the SD card and create `/apple1/tape/BASIC.MAP` containing:
   ```text
   AUTO
   E000.EFFF
   ```
   *(Alternatively, load BASIC into `$E000–$EFFF` via physical cassette or Woz Monitor hex dump and save it directly from the emulator using `*E000.EFFFW BASIC.DAT AUTO`.)*
2. Type `E000R` at the `\` prompt to cold-start Integer BASIC (`>` prompt).
3. If you press `Ctrl-]` to return to the Woz Monitor, type `E2B3R` to warm-start BASIC without erasing your program in RAM.

### Start addresses for SD files (`START`)
Any file saved to or loaded from the SD card can carry a start address, with or without `AUTO`. Add a `START` line to its `.MAP`, or give it when saving:

```text
0300.03FFW GAME.DAT START 300          (saves GAME.DAT and writes START 0300 into GAME.MAP)
E000.EFFFW BASIC.DAT AUTO START E000   (AUTO and START may be given in either order)
```

```text
GAME.MAP                  The same thing written by hand (also accepted: RUN 0300, START=0300)
  0300.03FF
  START 0300
```

After `R GAME.DAT` (or `0300.03FFR GAME.DAT`) the emulator prints `JUMP TO 0300 (0300R)` before `OK`; type `0300R` in the Woz Monitor to run it. A boot-time `AUTO` image prints the same line under its `AUTOLOAD:` message, and `L` lists it as `START 0300`. Range-based `W` and `R` commands return to WozMon when complete; management commands and `R [FILE.DAT]` stay at the `*` prompt. See [CASSETTE.md](CASSETTE.md) for the command reference.

### Replacing the Woz Monitor from the SD card
With `AUTO_ROM_OVERWRITE` on, an `AUTO` image that covers `$FF00-$FFFF` replaces the built-in monitor at power-up. `FF00.FFFFW WOZMON.DAT AUTO` at the `*` prompt saves the built-in one as a starting point. See `README.txt` for the details and the recovery procedure.

---

## 4. System Memory Map

The memory map is configured in `main.c` via the `regions[]` table and decoded on a per-256-byte-page basis (`kind[256]`):

| Address Range | Page Kind | Size | Description |
| :--- | :--- | :--- | :--- |
| `$0000 – $7FFF` | `K_RAM` | 32 KB | Contiguous user RAM (Zero Page `$00`, Stack `$01`, Monitor Buffer `$0200`) |
| `$8000 – $BFFF` | `K_EXT` | 16 KB | **External bus** (internal RAM if built with `EXT_BUS=OFF` or `EXT_WIN_8000=OFF`) |
| `$C000 – $C0FF` | `K_ACI` | 256 B | Cassette I/O space (`$C0F0` = `ACI_TRAP_ADDR` firmware hook) |
| `$C100 – $C1FF` | `K_ROM` | 256 B | Emulated Apple Cassette Interface ROM (`aci_rom.h`); replaceable by a boot-time `AUTO` image |
| `$C200 – $CFFF` | `K_EXT` | 3.5 KB | **External bus** (internal RAM if built with `EXT_BUS=OFF`) |
| `$D000 – $D0FF` | `K_PIA` | 256 B | Motorola 6821 PIA (`$D010–$D013` keyboard & display I/O) |
| `$D100 – $DFFF` | `K_EXT` | 3.75 KB | **External bus** (internal RAM if built with `EXT_BUS=OFF`) |
| `$E000 – $EFFF` | `K_RAM` | 4 KB | Read/write RAM (e.g., Integer BASIC autoloaded from `<APPLE1_ROOT>/tape`) |
| `$F000 – $FEFF` | `K_RAM` | 3.75 KB | Contiguous user RAM (available for Krusader or custom tape images) |
| `$FF00 – $FFFF` | `K_ROM` | 256 B | Steve Wozniak's Woz Monitor ROM (`wozmon.h`); replaceable by a boot-time `AUTO` image |

Notes:

* `K_EXT` pages send every CPU read and write out on the external bus (`ext_bus.c`). Tape `SAVE`/`LOAD`/`AUTO` reach them too, so external RAM can be saved to and loaded from the SD card. The 6502 itself can never write a `K_ROM` page; only the boot-time autoload can, and only with `AUTO_ROM_OVERWRITE` on.
* The interrupt vectors `$FFFA` (NMI) and `$FFFE` (IRQ) live in the monitor ROM page. The stock monitor has IRQ = `$0000` and NMI = `$0F00`, so load a monitor image with real vectors if you use interrupts (see [EXT_BUS.md](EXT_BUS.md)).
* Code *executing* from a `K_EXT` window runs at roughly half speed; data and I/O access is not affected.

---

## 5. Firmware Architecture & Main Functions (`main.c`)

### Memory & Bus Emulation
* **`map_init()`**
  Populates the 256-entry `kind[]` page lookup table from `regions[]`, zeroes all 64 KB of `mem[]`, fills `$C000–$C0FF` with `$FF`, and copies the embedded `aci_rom` (`$C100`) and `wozmon_rom` (`$FF00`) images into place.
* **`bus_read(uint16_t addr)` / `bus_write(uint16_t addr, uint8_t v)`**
  Fast-path memory accessors called by `cpu6502.h` on every 6502 bus cycle. Uses `kind[addr >> 8]` with `__builtin_expect` branch hints so standard RAM/ROM accesses execute in a single array lookup, while `K_PIA`, `K_ACI` and `K_EXT` pages route to `special_read()` / `special_write()` (placed in SRAM via `__not_in_flash_func`), which call the PIA, ACI or external-bus handler.

### 6821 PIA & USB Console (`$D010 – $D013`)
* **`kbd_poll()`**
  Polls `getchar_timeout_us(0)` for incoming USB CDC characters. Intercepts `Ctrl-]` (`0x1D`) to trigger a machine reset, normalizes `LF`/`CRLF` into Apple-1 `CR` (`0x0D`), converts lowercase ASCII to uppercase, and latches valid keys into `pia.key`.
* **`pia_read(uint16_t addr)` / `pia_write(uint16_t addr, uint8_t v)`**
  Emulates the four 6821 PIA registers (`KBD`, `KBDCR`, `DSP`, `DSPCR`), including bit 2 Data Direction Register (DDR) selection and optional 60 chars/sec display busy timing (`DSP_BUSY_CYCLES`).
* **`dsp_putc(uint8_t v)` / `out_flush()`**
  Buffers characters written to `$D012` (`DSP`) into `outbuf[256]`, filters out Woz Monitor reset `$7F` dummy writes, expands `CR` to `CRLF`, and flushes to USB CDC at the end of each 1 ms emulation slice.

### Cassette Trap & Execution Loop
* **`aci_write(uint16_t addr, uint8_t v)`**
  Monitors writes to the `$C000–$C0FF` I/O page. When the `$C100` ROM finishes reading a command line into `$0200` and writes to `ACI_TRAP_ADDR` (`$C0F0`), this function illuminates the status LED and invokes `aci_execute(&aci_host)` in `aci.c`; the ACI status register directs range-based transfers back to WozMon while command utilities remain at the `*` prompt.
* **`machine_reset()`**
  Clears the 6821 PIA state, pulses `/RES` to the external peripherals (`ext_bus_reset()`), and invokes `cpu_reset()` to load the 6502 Program Counter from `$FFFC–$FFFD`, leaving all RAM contents untouched.
* **`main()`**
  Optionally raises the core voltage and sets the system clock (`SYS_CLOCK_KHZ`), initializes USB stdio, starts PHI2 and the external bus (`ext_bus_init()`), initializes the status LED, builds the memory map, waits for a USB terminal connection, calls `aci_autoload(&aci_host)` (with ROM writes temporarily allowed, see `AUTO_ROM_OVERWRITE`) to load any `AUTO`-flagged tape images from `<APPLE1_ROOT>/tape` into RAM, and enters the main emulation loop. Executes `cpu_run(SLICE_CYCLES)` (1,000 cycles ≈ 1 ms per slice) and paces execution against `time_us_64()` so the virtual 6502 runs at the authentic **1.022727 MHz** Apple-1 clock speed.

### External Bus & Interrupts (`ext_bus.c`, `ext_bus.pio`, `cpu6502.h`)
* **`ext_bus_init(phi2_hz)`** claims two PIO state machines: `ext_phi2` generates PHI2 on its own, so CPU, USB and SD activity cannot disturb it, and `ext_bus` performs one bus cycle per PHI2 period (address latched in two bytes, then the data phase). It also sets up the IRQ/NMI pins.
* **`ext_bus_read()` / `ext_bus_write()`** are the `K_EXT` handlers. Writes are posted into a 4-deep FIFO; a read blocks for about 1-2 us.
* **`ext_bus_sync()`**, **`ext_bus_irq_confirm()`**, **`ext_bus_nmi_edge()`** support interrupts: NMI is latched in hardware, and a low `/IRQ` is re-checked after queued writes have drained so a handler is not re-entered by a stale level.
* **`cpu6502.h`** takes interrupts between instructions through the optional `CPU_NMI_POLL()` / `CPU_IRQ_POLL()` hooks (both default to "never", which is the original behaviour). An interrupt takes 7 cycles and vectors through `$FFFA` / `$FFFE`.

---

## 6. Source Files

| File | Purpose |
| :--- | :--- |
| `main.c` | Memory map, PIA, USB console, main loop, overclock |
| `cpu6502.h` | 6502 core (with optional IRQ/NMI hooks) |
| `aci.c`, `aci.h`, `aci_rom.h` | Cassette interface: commands, SD images, tape audio read/write |
| `ext_bus.c`, `ext_bus.h`, `ext_bus.pio` | External bus, PHI2, interrupt inputs |
| `wozmon.h` | Embedded Woz Monitor image |
| `hw_config.c` | SD card (SPI0) configuration |
| `README.txt` | SD card layout, boot autoload, monitor replacement |
| `CASSETTE.md` | Cassette interface guide |
| `EXT_BUS.md` | External bus, interrupts, overclocking, wiring and timing |
| `ext_bus_wiring.xlsx` | Pin-by-pin connection list for the external bus parts |
| `tools/` | PIO timing simulator and host-side tests (see below) |

---

## 7. Testing & Status

Run from the project root, no Pico SDK needed:

```bash
bash tools/host_test/run.sh          # memory map, interrupt and SD start-address tests
cd tools && python3 test_ext_bus.py 200000000   # PIO bus timing simulation at 200 MHz
```

* The host tests compile the real `main.c`, `ext_bus.c` and `aci.c` against small stubs of the SDK; the SD-card tests use a small in-memory FAT stand-in. `tools/host_test/legacy/aci_before_start.c` is a snapshot of `aci.c` from before the `START` feature, kept only so the tests can prove that nothing that existed before changed (the same scenarios must give identical output).
* **Hardware status** (please keep this line up to date as you test): the **external bus, PIO timing, IRQ/NMI, 200 MHz overclock and ROM replacement have not been hardware-tested as of this writing**; their timing figures come from the simulation.
