; ---------------------------------------------------------------------------
; led_counter.asm - count 0 through 15 on the four latched output LEDs
;
; Load the hex listing at $0300 through the Woz Monitor on CDC0, then run
; 0300R. The counter is written to $C500 about once per second and repeats.
; Bit 0 drives GP2, bit 1 GP3, bit 2 GP4, and bit 3 GP5 (high = on).
; Reset the Pico (Ctrl-]) to stop and return to the Woz Monitor.
;
; The nested delay is about 0.97 seconds at the emulator's 1.022727 MHz
; Apple-1 clock, plus a small amount of loop overhead.
; ---------------------------------------------------------------------------

LED_OUT EQU $C500
COUNT   EQU $00

        ORG $0300

START   LDA #$00
        STA COUNT

LOOP    LDA COUNT
        STA LED_OUT
        JSR DELAY
        INC COUNT
        LDA COUNT
        AND #$0F
        STA COUNT
        JMP LOOP

DELAY   LDA #$03
OUTER   LDX #$00
MID     LDY #$00
INNER   DEY
        BNE INNER
        DEX
        BNE MID
        SEC
        SBC #$01
        BNE OUTER
        RTS

; Woz Monitor hex:
;   0300: A9 00 85 00 A5 00 8D 00 C5 20 17 03 E6 00 A5 00
;   0310: 29 0F 85 00 4C 04 03 A9 03 A2 00 A0 00 88 D0 FD
;   0320: CA D0 F8 38 E9 01 D0 F1 60
