# Apple-1 Emulator for Raspberry Pi Pico / Pico 2 (`apple1_pico`)

This is one of four projects for the pico,  RunCPM, RC2040 and RC2040-ROMWBW are the others, sof far. They all use the same PCB so you can switch between them by just uploading the .uf2 file for the one you want.

An Apple-1 computer emulator running on the **Raspberry Pi Pico (RP2040)** and **Raspberry Pi Pico 2 (RP2350)**, featuring cycle-accurate 1.023 MHz 6502 CPU throttling, USB CDC serial console I/O, unified SD-card tape & boot image loading, and real-time audio cassette interface support.

---

## 1. Hardware Setup & Pinout

By default, ACIA emulation is off and the Pico exposes one virtual serial port: the **first enumerated PC serial port (CDC0)** is the Apple-1 console. Enable the emulated 68B50 ACIA and its second port (CDC1) with `ACIA=ON` in the SD card configuration file; the ACIA maps to `$C400/$C401`. Open CDC0 first and leave it connected: the emulator waits for this console before printing the startup banner and running the 6502. SPI0 supports an optional microSD card module, and two GPIO pins provide physical cassette tape I/O.

| Peripheral | Function | Raspberry Pi Pico Pin | Notes |
| :--- | :--- | :--- | :--- |
| **USB CDC0** | Apple-1 console | Micro-USB / USB-C | First enumerated PC serial port; open this port for the banner, Woz Monitor, keyboard, and display |
| **USB CDC1** | Emulated 68B50 ACIA | Same USB connection | Present when `ACIA=ON` in CONFIG.INI; independent ACIA byte stream at `$C400/$C401` |
| **SD Card** | `MISO` | `GP16` (Pin 21) | SPI0 RX |
| **SD Card** | `CS` (`SS`) | `GP17` (Pin 22) | SPI0 CSn |
| **SD Card** | `SCK` | `GP18` (Pin 24) | SPI0 SCK |
| **SD Card** | `MOSI` | `GP19` (Pin 25) | SPI0 TX |
| **Cassette** | Audio Out (`W`) | `GP0` (Pin 1) | 1000/2000 Hz FSK output (see [CASSETTE.md](CASSETTE.md)) |
| **Cassette** | Audio In (`R`) | `GP26` / `ADC0` (Pin 31) | 1.65 V DC-biased audio input |
| **Output LEDs** | Four latched outputs | `GP2`–`GP5` | Available with `LED_LATCH=ON` in CONFIG.INI; `$C500` bits 0–3 drive GP2–GP5, high = on |
| **Status LED** | Activity Indicator | On-board LED (`GP25`) | Flashes on boot/reset and during physical cassette data reads/writes; lit during SD-card I/O |

### SD Card Directory Layout
Just like the original Apple-1—where only the Woz Monitor resided in ROM and Integer BASIC was loaded from tape—all SD-card images live in a single unified `/apple1/tape/` folder. Format the microSD card as **FAT32** and place your files in the following structure:
```text
/
/apple1
       ├── CONFIG.INI           # Optional device settings
       └── tape/
           ├── BASIC.DAT            # Apple-1 Integer BASIC binary image
           ├── BASIC.MAP            # Map file with "AUTO", "ENTRY E000" + "E000.EFFF"
           ├── PROGRAM.DAT          # Saved binary tape images
           └── PROGRAM.MAP          # Range map; optional ENTRY address shown by *L/*DIR
```
`apple1` is the default root folder. Choose another one at build time with `cmake -DAPPLE1_ROOT=myfolder ..` (a plain folder name, no slashes); all tape and autoloaded images then use `/myfolder/tape/`.

Add `ENTRY 0300` to a `.MAP`, or save it with `0300.03FFW PROGRAM.DAT ENTRY 300`. The address is shown by `L`/`DIR` as a reminder; it does not automatically run the program. `AUTO` and `ENTRY` can be used together. `L`/`DIR` shows each file on one line with its name padded to 12 characters, hexadecimal size, ranges, and any `ENTRY=address` or `AUTO` metadata.

### Device configuration

Copy `sdcard/apple1/CONFIG.INI` to the root folder on the SD card (normally `/apple1/CONFIG.INI`). Set either device independently.

```ini
ACIA=ON
LED_LATCH=ON
```

Use `OFF` to disable a device. Both default to off if the file is missing, unreadable, or the setting is invalid. Settings are read at power-up before USB enumeration. Restart the Pico after editing the file. With ACIA enabled, USB exposes CDC1 as well as the console. With the LED latch enabled, GP2–GP5 are initialized as outputs. Disabled device addresses remain RAM.

### Boot-Time ROM Overrides

An `AUTO`-flagged image can replace bytes in the emulated ROM pages `$C100–$C1FF` (ACI) and `$FF00–$FFFF` (Woz Monitor) during cold boot. For example, to load a custom 256-byte Woz Monitor, put its bytes in `CUSTOMMON.DAT` and use this map:

```text
AUTO
FF00.FFFF
```

The built-in ROM contents remain the defaults wherever an AUTO image does not write. This ROM-write permission applies only to boot autoloading; ordinary cassette `R` loads and emulated 6502 writes still ignore ROM destinations. PIA and ACI I/O pages remain protected from autoload writes; the ACIA I/O page is protected when `ACIA=ON` in CONFIG.INI, and the `$C500` output latch is protected when `LED_LATCH=ON` in CONFIG.INI.

## CMake Configuration Options

CMake options can be supplied as `-DNAME=value` when configuring a build. These values are saved in that build directory's CMake cache, so use a separate build directory for each board configuration.

| Option | Default | Purpose |
| :--- | :--- | :--- |
| `PICO_BOARD` | `pico` (Pico SDK default) | Selects the hardware board definition. Use `pico` for Raspberry Pi Pico (RP2040) or `pico2` for Raspberry Pi Pico 2 (RP2350). The board choice also selects the matching SDK platform. |
| `APPLE1_ROOT` | `apple1` | Name of the top-level folder used for emulator files on the SD card. Use a plain folder name without slashes, for example `-DAPPLE1_ROOT=retroapple`. |
| `PICO_SDK_PATH` | From the `PICO_SDK_PATH` environment variable | Path to the Raspberry Pi Pico SDK checkout. Pass `-DPICO_SDK_PATH=/path/to/pico-sdk` to select it for a build. |
| `FATFS_DIR` | `lib/no-OS-FatFS-SD-SDIO-SPI-RPi-Pico` in this project | Path to the FatFs SD-card library. Change this only if the library is kept elsewhere. |
| `PICO_USE_FASTEST_SUPPORTED_CLOCK` | `0` | With a Pico SDK version that supports it, set to `1` to select the fastest officially supported system clock for the selected platform. This is an SDK-selected clock, not a setting for an arbitrary overclock frequency. |

Examples:

```bash
# Raspberry Pi Pico (RP2040)
cmake -S . -B build-pico -DPICO_BOARD=pico

# Raspberry Pi Pico 2 (RP2350), storing emulator files under /retroapple/tape/
cmake -S . -B build-pico2 -DPICO_BOARD=pico2 -DAPPLE1_ROOT=retroapple

# Use the older SPI library for SDSC cards
cmake -S . -B build-legacy -DAPPLE1_SD_LIBRARY=LEGACY_SPI

# Pico using the fastest clock supported by the installed Pico SDK
cmake -S . -B build-fast -DPICO_BOARD=pico -DPICO_USE_FASTEST_SUPPORTED_CLOCK=1
cmake --build build-fast -j4
```

The emulator still runs the Apple-1 CPU at its software-throttled **1.022727 MHz**. The Pico system clock affects the microcontroller's available processing headroom; it does not change the emulated Apple-1 clock. The project does not currently expose a custom MHz clock option. For example, Pico SDK 2.1.1 added a supported **200 MHz** system clock configuration for RP2040; the fastest-clock flag uses what the installed SDK supports. See the [Pico SDK board selection guidance](https://github.com/raspberrypi/pico-sdk#building) and [SDK release notes for clock support](https://github.com/raspberrypi/pico-sdk/releases) for details that depend on your installed SDK version.

---

## 2. Building & Flashing

1. Ensure `PICO_SDK_PATH` is set in your environment and the included FatFs library has `lib/no-OS-FatFS-SD-SDIO-SPI-RPi-Pico/src/CMakeLists.txt`.
2. Build for **Raspberry Pi Pico (RP2040)** or **Pico 2 (RP2350)**:
   ```bash
   mkdir build && cd build
   cmake ..                     # Add -DPICO_BOARD=pico2 for Raspberry Pi Pico 2
                                # Add -DAPPLE1_ROOT=name to use /name on the SD card instead of /apple1
   make -j4
   ```
3. Hold **BOOTSEL** while plugging in the Pico and copy `apple1.uf2` onto the `RPI-RP2` / `RP2350` mass-storage drive.

---

## 3. User Operating Guide

### Connecting a Serial Terminal
Open a serial terminal (PuTTY, Tera Term, `minicom`, `screen`, or `tio`) on the **first enumerated serial port, CDC0**. This is the Apple-1 console. The emulator waits for CDC0 to connect before starting; the banner and Woz Monitor prompt appear here, not on the ACIA port. When `ACIA=ON`, the second enumerated port, CDC1, is reserved for programs using the emulated ACIA. PC-assigned port names such as `COM3` and `COM4` can vary; use the interface labels **Apple-1 Terminal** and **68B50 ACIA** when available.

```text
APPLE-1 ON PICO v2.5   (CTRL-] = RESET)
AUTOLOAD: BASIC.DAT (E000.EFFF)
```

* **Reset Key (`Ctrl-]`):** Acts as the Apple-1 hardware **RESET** button. Clears the 6821 PIA registers, resets the 6502 CPU from `$FFFC–$FFFD`, flashes the LED once, and preserves RAM and any AUTO-loaded ROM overlays.
* **Uppercase Conversion:** Lowercase letters typed on a modern keyboard are automatically converted to uppercase to match the Apple-1's ASCII character set.
* **Backspace / Delete:** Both `Backspace` (`0x08`) and `DEL` (`0x7F`) map to the Apple-1 rubout character (`_`).

### Using the 68B50 ACIA (CDC1; when enabled)
CDC1 is a separate, full-duplex byte stream connected to the emulated 68B50. Bytes sent by the PC become ACIA receive data; bytes written by 6502 software are sent back to the PC on CDC1. The two PC serial ports are not automatically bridged: the 6502 program must read or write the ACIA registers. The CDC1 host baud setting does not clock USB bytes; the emulated ACIA control register selects the transmit pacing.

| Address | 6502 operation | Function |
| :--- | :--- | :--- |
| `$C400` | Read | Status: bit 0 = receive data ready (RDRF); bit 1 = transmit register empty (TDRE) |
| `$C400` | Write | Control register: word format, divisor, and reset |
| `$C401` | Read | Receive data; reading clears RDRF |
| `$C401` | Write | Transmit data to CDC1 |

The simulated ACIA clock is 19.2 kHz. Its clock divisor selections produce 19,200 baud (÷1), 1,200 baud (÷16), or 300 baud (÷64). For 19,200 baud, 8 data bits, no parity, and 1 stop bit, write `$15` to `$C400`. Polling is supported; ACIA IRQs are not implemented. USB CDC does not model UART voltage levels, parity errors, or bit-by-bit receive timing.

To test both ports, enter this Woz Monitor hex program on CDC0, then run `0300R`. It sends CDC0 keyboard characters to the ACIA and displays ACIA input on the Apple-1 console while echoing it back on CDC1. The matching assembler source and hex listing are in [`asm/acia_bridge_test.asm`](asm/acia_bridge_test.asm):

```text
0300: A9 15 8D 00 C4
0305: AD 00 C4 29 01 F0 17
030C: AD 01 C4 8D 12 D0 85 00
0314: AD 00 C4 29 02 F0 F9
031B: A5 00 8D 01 C4 4C 05 03
0323: AD 11 D0 30 03 4C 05 03
032B: AD 10 D0 29 7F 85 00 8D 12 D0 4C 14 03
```

Keep CDC0 open while testing; connect a second terminal to CDC1. Disable local echo in the CDC1 terminal if you want to distinguish the emulator's returned characters from text echoed locally by the terminal application. The test program runs continuously; reset the Pico to return to Woz Monitor.

### Woz Monitor Quick Reference (`$FF00`)
Upon boot or reset, the Woz Monitor displays a `\` prompt:

| Command | Example | Description |
| :--- | :--- | :--- |
| `ADDR` | `FF00` | Examine a single byte at `$FF00` |
| `START.END` | `E000.E01F` | Dump memory range in hex |
| `ADDR: BYTE ...` | `0300: A9 41 20 EF FF 00` | Deposit bytes starting at `$0300` |
| `ADDR R` | `E000R` | Execute 6502 code starting at `$E000` (launches BASIC) |
| `C100R` | `C100R` | Enter the Apple Cassette Interface (`*` prompt; see `CASSETTE.md`) |

### Latched Output LEDs (`$C500`; when enabled)
Set `LED_LATCH=ON` in CONFIG.INI and restart to enable the 8-bit output latch. It updates the four physical LEDs whenever the 6502 writes `$C500`, in BASIC it would be POKE -15104. Bit 0 controls GP2, bit 1 GP3, bit 2 GP4, and bit 3 GP5; a high bit turns its LED on. Enter `C500: 0F` in the Woz Monitor to turn all four on, `C500: 00` to turn them all off, or `C500: 05` to turn on GP2 and GP4. Examining `$C500` reads back the last written byte. `$C501–$C5FF` remains ordinary RAM. The option is off by default, leaving the full `$C500–$C5FF` page as RAM.

For a running example, paste the Woz Monitor lines from [`asm/led_counter.hex`](asm/led_counter.hex) at the CDC0 prompt and enter `0300R`. The program counts from 0 to 15, displays each value on the LEDs for about one second, then repeats. Its commented assembly source is [`asm/led_counter.asm`](asm/led_counter.asm). Press `Ctrl-]` to reset and stop it.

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

---

## 4. System Memory Map

The memory map is configured in `main.c` via the `regions[]` table and decoded on a per-256-byte-page basis (`kind[256]`):

| Address Range | Page Kind | Size | Description |
| :--- | :--- | :--- | :--- |
| `$0000 – $BFFF` | `K_RAM` | 48 KB | Contiguous user RAM (Zero Page `$00`, Stack `$01`, Monitor Buffer `$0200`) |
| `$C000 – $C0FF` | `K_ACI` | 256 B | Cassette I/O space (`$C0F0` = `ACI_TRAP_ADDR` firmware hook) |
| `$C100 – $C1FF` | `K_ROM` | 256 B | Emulated Apple Cassette Interface ROM (`aci_rom.h`); replaceable by an AUTO image at boot |
| `$C200 – $C3FF` | `K_RAM` | 512 B | User RAM |
| `$C400 – $C4FF` | `K_RAM` (default) / `K_ACIA` (when enabled) | 256 B | RAM by default; optional polled 68B50 ACIA uses `$C400` status/control and `$C401` receive/transmit |
| `$C500 – $C5FF` | `K_RAM` (default) / `K_LED_LATCH` (when enabled) | 256 B | `$C500` is the 8-bit output latch when `LED_LATCH=ON` in CONFIG.INI; `$C501–$C5FF` remains RAM |
| `$C600 – $CFFF` | `K_RAM` | 2.5 KB | Contiguous user RAM |
| `$D000 – $D0FF` | `K_PIA` | 256 B | Motorola 6821 PIA (`$D010–$D013` and mirrors such as `$D0F0–$D0F3`) |
| `$D100 – $DFFF` | `K_RAM` | 3.75 KB | Contiguous user RAM |
| `$E000 – $EFFF` | `K_RAM` | 4 KB | Read/write RAM (e.g., Integer BASIC autoloaded from `<APPLE1_ROOT>/tape`) |
| `$F000 – $FEFF` | `K_RAM` | 3.75 KB | Contiguous user RAM (available for Krusader or custom tape images) |
| `$FF00 – $FFFF` | `K_ROM` | 256 B | Steve Wozniak's Woz Monitor ROM (`wozmon.h`); replaceable by an AUTO image at boot |

---

## 5. Firmware Architecture & Main Functions (`main.c`)

### Memory & Bus Emulation
* **`map_init()`**
  Populates the 256-entry `kind[]` page lookup table from `regions[]`, zeroes all 64 KB of `mem[]`, fills `$C000–$C0FF` with `$FF`, and copies the embedded `aci_rom` (`$C100`) and `wozmon_rom` (`$FF00`) images into place.
* **`bus_read(uint16_t addr)` / `bus_write(uint16_t addr, uint8_t v)`**
  Fast-path memory accessors called by `cpu6502.h` on every 6502 bus cycle. Uses `kind[addr >> 8]` with `__builtin_expect` branch hints so standard RAM/ROM accesses execute in a single array lookup, while I/O pages (`K_PIA`, `K_ACI`, and the optional `K_LED_LATCH` and `K_ACIA`) route to `special_read()` / `special_write()` (placed in SRAM via `__not_in_flash_func`).

### 68B50 ACIA & Second USB Serial Port (`$C400–$C401`; when enabled)
* USB CDC0 remains the Woz Monitor terminal; USB CDC1 is a separate host serial port for ACIA bytes. Connect to CDC1 to send input to the emulated 6502 or receive bytes written to the ACIA. Set `ACIA=ON` in CONFIG.INI and restart to enable this interface; it is off by default, leaving `$C400–$C4FF` as RAM.
* The simulated ACIA clock is **19.2 kHz**, so the 68B50 divide-by-1, divide-by-16, and divide-by-64 selections produce 19,200, 1,200, and 300 baud. This caps the simulated rate at 19,200; one fixed clock cannot produce every standard baud rate from those three divisor choices. The ACIA clocks queued output at the selected rate; USB CDC carries bytes without UART wire-level framing. Polling is supported; IRQ behavior is not wired yet.
* `acia_service()` moves CDC1 input into the ACIA receive register and drains queued transmit data. Additional input remains queued by TinyUSB until the 6502 reads the ACIA data register; parity, framing, and overrun error conditions are not currently modeled.

### 6821 PIA & USB Console (`$D010 – $D013`)
* **`kbd_poll()`**
  Polls `getchar_timeout_us(0)` for incoming USB CDC characters. Intercepts `Ctrl-]` (`0x1D`) to trigger a machine reset, normalizes `LF`/`CRLF` into Apple-1 `CR` (`0x0D`), converts lowercase ASCII to uppercase, and latches valid keys into `pia.key`.
* **`pia_read(uint16_t addr)` / `pia_write(uint16_t addr, uint8_t v)`**
  Emulates the four 6821 PIA registers (`KBD`, `KBDCR`, `DSP`, `DSPCR`), including their mirrors in `$D0xx` where address bit 4 is set. For example, Huston BASIC uses `$D0F2` as a mirror of `$D012`. Bit 2 selects the Data Direction Register (DDR) or data register, and `DSP_BUSY_CYCLES` controls optional 60 chars/sec display busy timing.
* **`dsp_putc(uint8_t v)` / `out_flush()`**
  Buffers characters written to `$D012` or its mirrors (`DSP`) into `outbuf[256]`, filters out Woz Monitor reset `$7F` dummy writes, expands `CR` to `CRLF`, and flushes to USB CDC at the end of each 1 ms emulation slice.

### Cassette Trap & Execution Loop
* **`aci_write(uint16_t addr, uint8_t v)`**
  Monitors writes to the `$C000–$C0FF` I/O page. When the `$C100` ROM finishes reading a command line into `$0200` and writes to `ACI_TRAP_ADDR` (`$C0F0`), this function illuminates the status LED and invokes `aci_execute(&aci_host)` in `aci.c`.
* **`machine_reset()`**
  Clears the 6821 PIA and (when enabled) ACIA state and invokes `cpu_reset()` to load the 6502 Program Counter from `$FFFC–$FFFD`, leaving all RAM contents untouched.
* **`main()`**
  Initializes TinyUSB with CDC0 and, when enabled, CDC1; builds the memory map; waits for the CDC0 terminal connection; calls `aci_autoload(&aci_host)` to load any `AUTO`-flagged tape images from `<APPLE1_ROOT>/tape` into RAM or ROM pages; and enters the main emulation loop. Executes `cpu_run(SLICE_CYCLES)` (1,000 cycles ≈ 1 ms per slice), services USB and (when enabled) the ACIA, and paces execution against `time_us_64()` so the virtual 6502 runs at the authentic **1.022727 MHz** Apple-1 clock speed.
