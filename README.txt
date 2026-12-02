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

Start address (optional, works for any SD file, with or without AUTO):
  Add a line "START 0300" to a file's .MAP (also accepted: "RUN 0300" or "START=0300"), or save
  from the * prompt with START at the end, e.g. "0300.03FFW GAME.DAT START 300" (AUTO and START
  may be given in either order). After "R GAME.DAT" (or "0300.03FFR GAME.DAT") the emulator then
  prints where to jump before OK, for example:

    JUMP TO 0300 (0300R)

  and a boot-time AUTO image prints the same line under its AUTOLOAD message. "L" lists it as
  "START 0300". Type 0300R in the Woz Monitor to run it. Files without a START line behave exactly
  as before, and the cassette (audio) commands are not affected.

Replacing the Woz Monitor (or the cassette ROM) from the SD card:
  An AUTO image may also cover the ROM pages, which makes it possible to boot a different
  monitor without reflashing. At the * prompt save the built-in one as a starting point:

    FF00.FFFFW WOZMON.DAT AUTO

  This creates /apple1/tape/WOZMON.DAT and WOZMON.MAP (AUTO + FF00.FFFF). Replace WOZMON.DAT
  with your own 256-byte image (its reset vector at $FFFC/$FFFD is used at the next reset).
  Only images loaded at power-up can overwrite ROM; the * prompt R(ead) command never can.
  If there is no card or no such file, the built-in monitor is used. To recover from a bad
  image, delete the .MAP file (or its AUTO line) on the card. Build with
  -DAUTO_ROM_OVERWRITE=OFF to turn this off (AUTO images aimed at ROM are then ignored).

More documentation:
  README.md                    overview, pinout, build options, memory map, firmware reference
  CASSETTE.md                  cassette interface guide
  EXT_BUS.md                   external bus, IRQ/NMI, overclocking, wiring and timing
  ext_bus_wiring.xlsx          pin-by-pin connection list for the external bus parts
