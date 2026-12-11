SD card layout (FAT-formatted card in the Pico's SD slot). Copy the apple1 folder to the
root of the card:

  /apple1/tape/                  Unified folder for all "tape" images (folders are created
                                 on the first write):
                                   FILE.DAT  - raw binary bytes
                                   FILE.MAP  - memory range map (e.g. "0300.03FF")

Boot-time autoloading (for Integer BASIC, Krusader, etc.):
  Add the line AUTO to a file's .MAP (or save from the * prompt with AUTO at the end,
  e.g. "E000.EFFFW BASIC.DAT AUTO") to load that image into RAM automatically at power-up:

    /apple1/tape/BASIC.DAT       4096-byte Apple-1 Integer BASIC binary
    /apple1/tape/BASIC.MAP       Contains:
                                   AUTO
                                   E000.EFFF

  Start BASIC with E000R in the Woz Monitor. Pressing Ctrl-] resets the CPU and PIA while
  leaving all autoloaded images intact in RAM.

Entry point reminder (display-only):
  Save an optional entry address with a tape image, for example
  "0300.03FFW GAME.DAT ENTRY 300". This adds "ENTRY 0300" to GAME.MAP and the
  address appears in the *L / *DIR listing. It does not run the program.
  ENTRY can be combined with AUTO, for example "E000.EFFFW BASIC.DAT AUTO ENTRY E000".

The BASIC image is not supplied with the project. The folder name comes from the CMake
option APPLE1_ROOT (default "apple1").

Latched output LEDs:
  Four LEDs on GP2-GP5 are controlled by the 8-bit latch at $C500. Bits 0-3 map
  to GP2-GP5 (high = on). At the Woz Monitor prompt, enter "C500: 0F" to turn
  all four on, "C500: 00" to turn them off, or examine C500 to read the last
  written byte. $C501-$C5FF remains RAM.

USB serial ports:
  The first serial port enumerated by the PC (USB CDC0, usually labelled
  "Apple-1 Terminal") is the Apple-1 console. Open it to see the startup banner
  and Woz Monitor prompt; leave it connected while the emulator runs.
  By default, the second port (USB CDC1, usually labelled "68B50 ACIA") is the
  emulated ACIA at $C400/$C401. The 6502 program controls this port; it is not
  an automatic bridge to the Apple-1 console. Configure with
  -DAPPLE1_ENABLE_ACIA=OFF to omit the ACIA and second USB port; $C400-$C4FF
  is then RAM. See README.md for the ACIA register map and two-port test.
