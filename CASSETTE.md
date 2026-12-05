# Apple-1 Pico Cassette Interface Guide

Technical reference, hardware wiring, and operating manual for the physical audio cassette and SD-card interface in **apple1_pico** (`aci.c`).

---

## 1. Hardware Wiring & Pinout

The emulator uses two GPIO pins on the Raspberry Pi Pico / Pico 2 to communicate directly with a standard compact cassette recorder:

| Function | Pico Pin | Direction | Target Cassette Jack | Signal Characteristics |
| :--- | :--- | :--- | :--- | :--- |
| **Tape Out (`W`)** | `GP0` (Pin 1) | Output | **MIC** or **Line-In** | 3.3 V square wave (1000 Hz / 2000 Hz) |
| **Tape In (`R`)** | `GP26 / ADC0` (Pin 31) | Input | **EAR** or **Headphone** | 1.65 V DC-biased AC audio (0 V – 3.3 V) |
| **Ground** | `GND` (Pin 3 / Pin 38) | Common | **Sleeve / Ground** | Common audio ground reference |

### Wiring Schematic

```text
  WRITING TO TAPE (Pico -> Cassette Recorder MIC / Line-In)
  ---------------------------------------------------------
                   10k     1uF - 10uF
  GP0 (Pin 1) o----[]--------||---------+---------> To Cassette MIC
                        |
                       [ ] 100ohm
                        |
  Pico GND    o--------------------+---------------> To Cassette Sleeve / Ground


  READING FROM TAPE (Cassette Recorder EAR / Headphone -> Pico)
  -------------------------------------------------------------
  Pico 3.3V   o--------[ 10k ]-----+
                                   |
                     1uF - 10uF    +---------> GP26 / ADC0 (Pin 31)
  Cassette    o---------||---------+
  EAR / Phones                     |
                                [ 10k ]
                                   |
  Pico GND    o--------------------+---------> To Cassette Sleeve / Ground
```

* **DC Blocking (`1 µF – 10 µF`):** Prevents DC bias currents from entering your cassette deck or damaging the Pico's ADC pin.
* **Output Attenuation:** A cassette deck's `MIC` jack expects ~10–50 mV. Feeding 3.3 V directly will saturate the tape; adjust the 10 kΩ potentiometer until recordings sound clean without distortion.
* **Input Biasing:** Two equal `10 kΩ` resistors hold `GP26` at `1.65 V` (ADC reading ~2048) so negative audio swings stay safely within `0 V – 3.3 V`.

---

## 2. User Operating Guide

From the Woz Monitor (`\` prompt), launch the Apple Cassette Interface ROM by typing:

```text
C100R
```

The emulator prints `*` and waits for a command.

### Command Reference

| Command | Target | Description |
| :--- | :--- | :--- |
| `0300.03FFW` | **Physical Cassette** | Record `$0300–$03FF` to tape via `GP0` (no filename given) |
| `0300.03FFR` | **Physical Cassette** | Load `$0300–$03FF` from tape via `GP26` (no filename given) |
| `0100.01FFW 0300.03FFW` | **Physical Cassette** | Record multiple non-contiguous ranges back-to-back in one pass |
| `0300.03FFW FILE.DAT` | **SD Card** | Save `$0300–$03FF` to `/apple1/tape/FILE.DAT` + `FILE.MAP` |
| `0300.03FFW FILE.DAT START 300` | **SD Card** | Save `$0300–$03FF` and record a start address (`START 0300`) in `FILE.MAP`; works with or without `AUTO` |
| `E000.EFFFW BASIC.DAT AUTO` | **SD Card (Autoload)** | Save `$E000–$EFFF` to `/apple1/tape/BASIC.DAT` and add `AUTO` to `BASIC.MAP` for automatic boot loading |
| `0300.03FFR FILE.DAT` | **SD Card** | Load `/apple1/tape/FILE.DAT` into `$0300–$03FF` (prints `JUMP TO 0300 (0300R)` if `FILE.MAP` has a `START` line) |
| `R [FILE.DAT]` | **SD Card** | Load `/apple1/tape/FILE.DAT` (or `TAPE.DAT`) using `.MAP` ranges (prints the `JUMP TO` line if the `.MAP` has a `START` line) |
| `L` or `DIR` | **SD Card** | List all `.MAP`-indexed tape files in `/apple1/tape` (`[AUTO]` marks boot-loaded images, `START` shows the start address) |
| `M OLD.DAT NEW.DAT` | **SD Card** | Rename a tape image and its companion `.MAP` file |
| `D FILE.DAT` | **SD Card** | Delete a tape image and its companion `.MAP` file |
| `?` | Console | Print summary of available commands |
| *(Blank line / RETURN)* | Console | Exit ACI and return to the Woz Monitor (`\`) |

> **Returning to Woz Monitor:** Range-based `W` and `R` commands (including physical-cassette transfers and SD commands with explicit address ranges) return to the Woz Monitor after finishing. Management commands, `L`, `?`, and `R [FILE.DAT]` stay at the `*` prompt. A blank line always exits the ACI.

> **SD root folder:** `/apple1` is the default. Choose another folder at build time with `cmake -DAPPLE1_ROOT=myfolder ..` (a plain name, no slashes); all tape and autoloaded images then use `/myfolder/tape/`.

> **Boot Autoloading via `.MAP` Files:** Any image in `/apple1/tape/` whose `.MAP` file contains the `AUTO` directive (either on its own line or after a range, e.g., `E000.EFFF AUTO`) is automatically loaded into RAM at cold boot. Because Integer BASIC on the original Apple-1 was distributed on cassette tape rather than ROM, placing `BASIC.DAT` + `BASIC.MAP` (with `AUTO`) in `/apple1/tape/` allows BASIC—or any other image—to load at power-up while remaining intact across `Ctrl-]` warm resets.

> **Start address (`START`):** A `.MAP` file may also contain `START 0300` (also accepted: `RUN 0300` or `START=0300`, 1–4 hex digits, optional `;` comment). It is independent of `AUTO`: it only tells the emulator what to display. After a load from the SD card (`R`) it prints `JUMP TO 0300 (0300R)` before `OK`, and a boot-time `AUTO` image prints the same line under its `AUTOLOAD:` message; type `0300R` in the Woz Monitor to run it. Save one from the `*` prompt with `0300.03FFW FILE.DAT START 300` (`AUTO` and `START` can be given in either order). Without a `START` line nothing changes, and the physical-cassette (audio) commands never read or write `.MAP` files.

> **Important Note on `$0200`:** Do not store test data in `$0200–$027F`. Both the Woz Monitor and the `$C100` ACI ROM use `$0200` as the live keyboard line buffer, overwriting it whenever you type a command. Use `$0300` or `$1000` for user programs and tests.

### Recording to Cassette (`W`)
1. Type `C100R` in the Woz Monitor to get the `*` prompt.
2. Press **RECORD + PLAY** on your cassette recorder.
3. Type your range command without a filename (e.g., `0300.03FFW`) and press `RETURN`.
4. The Pico's on-board LED turns on, generates a **10-second 1000 Hz leader tone**, transmits the sync bit and data bytes, outputs a trailing stop cycle, prints `OK`, and turns off the LED.
5. Press **STOP** on your cassette recorder.

### Loading from Cassette (`R`)
1. Rewind the tape to the start of the recording.
2. At the `*` prompt, type your range command without a filename (e.g., `0300.03FFR`), **do not press `RETURN` yet**.
3. Set the cassette player volume to roughly **50%–70%**.
4. Press **PLAY** on the cassette player, wait ~1–2 seconds into the leader tone, then press `RETURN`.
5. The Pico calibrates the audio midpoint, locks onto the 1000 Hz header and sync bit, loads the bytes into RAM, and prints `OK`.

---

## 3. Protocol & Firmware Routine Reference

### Apple-1 ACI Audio Protocol
`aci.c` implements Steve Wozniak's original Apple-1 FSK encoding, making recordings interchangeable with original Apple-1 hardware:
* **Leader Tone:** 10,000 cycles of **1000 Hz** (`500 µs` high + `500 µs` low = 10.0 seconds).
* **Sync Bit:** One half-cycle at **2000 Hz** (`250 µs` high) followed by one half-cycle at **1000 Hz** (`500 µs` low) = `750 µs` total.
* **Data Bits (MSB First):** Bit 7 down to Bit 0 per byte:
  * **Bit `1`:** One full cycle of **1000 Hz** (`500 µs` high + `500 µs` low = `1000 µs`).
  * **Bit `0`:** One full cycle of **2000 Hz** (`250 µs` high + `250 µs` low = `500 µs`).
* **Trailing Stop Cycle:** One extra `2000 Hz` cycle (`250 µs` high + `250 µs` low) after the final byte so the rising-edge detector has a clean closing edge for bit 0 of the last byte.

### Core Functions in `aci.c`

* **`aci_execute(const aci_host_t *h)`**
  Reads the user's command line from Apple-1 RAM at `$0200`, tokenizes memory ranges, filename, and the optional `AUTO` and `START addr` keywords, and dispatches either to the physical cassette routines (`nr > 0 && nw == 0`) or the FatFs SD-card routines.
* **`aci_autoload(const aci_host_t *h)`**
  Scans `/apple1/tape` at cold boot for any `.MAP` file containing the `AUTO` flag and loads its companion binary image into emulated RAM via `h->write()`.
* **`tape_audio_write(const aci_host_t *h, const range_t *rg, unsigned nr)`**
  Initializes `GP0` as a digital output, emits the 10-second 1000 Hz leader and `750 µs` sync bit, streams all specified memory ranges MSB-first via `h->read()`, and appends a trailing stop cycle.
* **`tape_calibrate_midpoint(void)`**
  Samples `GP26` (`ADC0`) 400 times, 50 µs apart (~20 ms), at the start of a read operation to determine the exact resting DC bias voltage, compensating for resistor tolerances.
* **`tape_wait_rising_edge(...)`**
  Polls the 12-bit ADC with hysteresis (`±45` counts / ~36 mV, `TAPE_ADC_HYSTERESIS`) and measures full rising-edge-to-rising-edge periods in microseconds, eliminating sensitivity to asymmetric tape clipping.
* **`tape_audio_read(const aci_host_t *h, const range_t *rg, unsigned nr)`**
  Waits up to 30 seconds (from `RETURN`) for the 1000 Hz leader: 100 consecutive half-cycles each between `375` and `750 µs` (about 50 cycles, 50 ms). The deadline is then restarted and the routine waits up to 15 more seconds for the sync pulse (a half-cycle shorter than `375 µs`) and aligns to the next rising edge. It then decodes each rising-edge-to-rising-edge cycle with a `750 µs` threshold (`> 750 µs` = `1`, `<= 750 µs` = `0`) and writes each byte to RAM via `h->write()`. Because the deadline restarts once the leader locks, the tape can be started anywhere in the 30 seconds after `RETURN`.

### Error Codes

| Error Message | Cause | Fix |
| :--- | :--- | :--- |
| `ERR TIMEOUT` | No 1000 Hz leader tone detected within 30 seconds of `RETURN`, or no sync pulse within 15 seconds after the leader locked | Increase playback volume slightly, check the tape is playing, or press Play before `RETURN` |
| `ERR TAPE ERR` | Audio signal lost mid-transfer (> 2 s gap between cycles) | Ensure tape did not end early and volume is steady |
