## **Saving and Loading BASIC Programs on the Apple 1**

Apple 1 BASIC does not have a built-in save or load command. On the original Apple 1, users utilized the Apple Cassette Interface (ACI) card to save and load the area of memory used by BASIC. Today, we can achieve the same result by capturing terminal output to a file using a terminal emulator. All you need are the correct memory addresses\!

## Memory Layout

Note that BASIC programs are stored from the highest available memory address (HIMEM) down to the lowest (LOMEM)—the reverse of what you might expect.

The commands described here are valid only after BASIC has run at least once to initialize Page 0 memory locations.

## Key Memory Locations

* **004A.004B**: 2-byte pointer to LOMEM (useful to know, though not strictly required).  
* **004C.004D**: 2-byte pointer to HIMEM. Normally starts at 4K, but varies depending on system configuration (e.g., 32K, 16K, 4K) or manual settings.  
* **00CA.00CB**: 2-byte pointer to the end of the last BASIC statement.

## Inspecting Memory Values

From WOZMON, inspect all three pointer values with a single line command:

```
004A.004B 004C.004D 00CA.00CB
```

Output when empty:

```
004A: 00 08
004C: 00 10
00CA: 00 10
```

Because memory addresses are stored in little-endian format (LSB, MSB), these values indicate:

* **LOMEM** \= 0800h  
* **HIMEM** \= 1000h  
* **PROGRAM\_END** \= 1000h (indicates no program currently in memory)

After entering a small BASIC program:

```
10 PRINT "HELLO WORLD"
20 END
```

Inspecting the memory pointers again gives:

```
004A.004B 004C.004D 00CA.00CB
004A: 00 08
004C: 00 10
00CA: E9 0F
```

Note that **PROGRAM\_END** has decreased to **0FE9h**.

## Saving a Program

We now have enough information to dump memory to a file using the WOZMON command:

```
004A.00FF 0FE9.1000
```

Before pressing **ENTER**, start capturing terminal output to a text file using your terminal emulator software.

This saves two memory ranges:

* **004A.00FF**: Page 0 variables used by BASIC.  
* **0FE9.1000**: The BASIC program body itself.

Example captured terminal dump:

```
004A: 00 08 00 10 00 00
0050: 00 00 00 FB 00 F7 00 00
0058: 00 00 00 FF 00 FF 00 00
0060: 00 00 00 FF 00 FF 00 00
0068: 00 00 00 FF 08 FF 01 ED
0070: 00 00 00 ED EC ED ED ED
0078: 00 00 00 FF 00 FF 00 40
0080: 00 00 00 F7 00 5B 00 00
0088: 00 00 00 EF 00 FF 00 00
0090: 00 00 00 FF 00 FF 0C 0F
0098: 00 00 00 7D 68 80 EE FF
00A0: 00 00 00 EF 00 FB 00 02
00A8: 00 00 00 FF 00 FF 00 00
00B0: 00 00 00 FF 80 BF 00 00
00B8: 00 00 00 FF 00 FD 00 00
00C0: 00 00 00 FF FF 03 03 FF
00C8: 04 B2 E9 0F 00 08 17 E8
00D0: 00 00 00 ED 00 00 01 00
00D8: 20 00 ED 0F FB 0F 00 00
00E0: 06 02 00 10 A0 0F 00 10
00E8: 00 00 00 FF 04 04 05 05
00F0: 04 06 00 00 00 FF 00 00
00F8: 00 B0 00 00 00 20 00 ED
0FE9: 12 0A 00 61 28 C8 C5
0FF0: CC CC CF A0 D7 CF D2 CC
0FF8: C4 29 01 05 14 00 51 01
1000: 00
```

## Loading a Program

Restoring your program is straightforward: paste the saved text dump directly back into WOZMON.

To launch BASIC without erasing the pasted memory content, perform a **warm start** using entry point **E2B3R** instead of the standard cold-start command (**E000R**). The warm start entry point skips BASIC's memory initialization sequence.

You can append **E2B3R** (and optionally a **RUN** command) directly to the end of your save file for automatic execution when pasted.

Example complete save file structure:

```
004A: 00 08 00 10 00 00
0050: 00 00 00 FB 00 F7 00 00
0058: 00 00 00 FF 00 FF 00 00
0060: 00 00 00 FF 00 FF 00 00
0068: 00 00 00 FF 08 FF 01 ED
0070: 00 00 00 ED EC ED ED ED
0078: 00 00 00 FF 00 FF 00 40
0080: 00 00 00 F7 00 5B 00 00
0088: 00 00 00 EF 00 FF 00 00
0090: 00 00 00 FF 00 FF 0C 0F
0098: 00 00 00 7D 68 80 EE FF
00A0: 00 00 00 EF 00 FB 00 02
00A8: 00 00 00 FF 00 FF 00 00
00B0: 00 00 00 FF 80 BF 00 00
00B8: 00 00 00 FF 00 FD 00 00
00C0: 00 00 00 FF FF 03 03 FF
00C8: 04 B2 E9 0F 00 08 17 E8
00D0: 00 00 00 ED 00 00 01 00
00D8: 20 00 ED 0F FB 0F 00 00
00E0: 06 02 00 10 A0 0F 00 10
00E8: 00 00 00 FF 04 04 05 05
00F0: 04 06 00 00 00 FF 00 00
00F8: 00 B0 00 00 00 20 00 ED
0FE9: 12 0A 00 61 28 C8 C5
0FF0: CC CC CF A0 D7 CF D2 CC
0FF8: C4 29 01 05 14 00 51 01
1000: 00
E2B3R
```

Have fun,  
Derek  
