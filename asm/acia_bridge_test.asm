; ---------------------------------------------------------------------------
; acia_bridge_test.asm - two-port 68B50 ACIA/Apple-1 console bridge test
;
; Load the assembled bytes at $0300 from CDC0 and run with 0300R. CDC0 keyboard
; characters are displayed locally and transmitted through the ACIA on CDC1.
; Characters received from CDC1 are displayed on CDC0 and echoed back to CDC1.
; Reset the Pico to return to the Woz Monitor.
;
; Control value $15 selects the ACIA's divide-by-1 setting and 8-N-1 format.
; The emulator's simulated ACIA clock is 19.2 kHz, so this is 19,200 baud.
; ---------------------------------------------------------------------------

ACIA_CTRL EQU $C400      ; read status / write control
ACIA_DATA EQU $C401      ; read receive data / write transmit data
PIA_KBD   EQU $D010      ; Apple-1 keyboard data
PIA_KBDCR EQU $D011      ; bit 7 = key ready
PIA_DSP   EQU $D012      ; Apple-1 display data
TEMP      EQU $00        ; temporary character storage

        ORG $0300

START   LDA #$15         ; 19,200 baud, 8-N-1
        STA ACIA_CTRL

LOOP    LDA ACIA_CTRL    ; ACIA character waiting?
        AND #$01
        BEQ CHECK_KEY
        LDA ACIA_DATA    ; read ACIA byte
        STA PIA_DSP      ; show it on the Apple-1 console
        STA TEMP

TX_WAIT LDA ACIA_CTRL    ; wait for ACIA transmit register empty
        AND #$02
        BEQ TX_WAIT
        LDA TEMP
        STA ACIA_DATA    ; echo/forward byte to CDC1
        JMP LOOP

CHECK_KEY
        LDA PIA_KBDCR    ; Apple-1 console key waiting?
        BMI KEY_READY
        JMP LOOP

KEY_READY
        LDA PIA_KBD
        AND #$7F          ; strip the Apple-1 keyboard's high bit
        STA TEMP
        STA PIA_DSP       ; echo key on CDC0 console
        JMP TX_WAIT       ; send key out through CDC1

; Woz Monitor hex:
;   0300: A9 15 8D 00 C4
;   0305: AD 00 C4 29 01 F0 17
;   030C: AD 01 C4 8D 12 D0 85 00
;   0314: AD 00 C4 29 02 F0 F9
;   031B: A5 00 8D 01 C4 4C 05 03
;   0323: AD 11 D0 30 03 4C 05 03
;   032B: AD 10 D0 29 7F 85 00 8D 12 D0 4C 14 03
