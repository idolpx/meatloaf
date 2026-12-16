; // Meatloaf - A Commodore 64/128 multi-device emulator
; // https://github.com/idolpx/meatloaf
; // Copyright(C) 2020 James Johnston
; //
; // Meatloaf is free software : you can redistribute it and/or modify
; // it under the terms of the GNU General Public License as published by
; // the Free Software Foundation, either version 3 of the License, or
; // (at your option) any later version.
; //
; // Meatloaf is distributed in the hope that it will be useful,
; // but WITHOUT ANY WARRANTY; without even the implied warranty of
; // MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
; // GNU General Public License for more details.
; //
; // You should have received a copy of the GNU General Public License
; // along with Meatloaf. If not, see <http://www.gnu.org/licenses/>.

; -----------------------------------------------------------------------------
; srqrecv -- receive bytes Meatloaf sends as pulses on the IEC SRQ line
;            ("iec send ..." on the Meatloaf console) and print them.
;
; Build: cl65 -t c64 -C c64-asm.cfg -u __EXEHDR__ -o srqrecv.prg srqrecv.s
; Use:   LOAD"SRQRECV",8 / RUN, then RUN/STOP to quit. Text prints as it is;
;        other bytes as $hh. A $01 marks the next byte as a percentage (the
;        progress of iec dump/write/copy), shown as "nnn%" at the top right.
;
; SRQ reaches only CIA1's FLAG input, which latches a falling edge, so the
; waveform (lib/bus/iec/IECSrqTx.h) carries each bit in the time between
; falling edges: a start pulse, then 8 pulses, bit 0 first, 200 us apart for
; a 0 and 400 us for a 1, then at least 1000 us of quiet before the next byte.
;
; Every falling edge raises a FLAG IRQ. The handler reads CIA1 timer B, which
; counts down from $FFFF at the CPU clock and is restarted at every edge, and
; classifies the time since the previous edge (in cycles, PAL 0.985 MHz /
; NTSC 1.023 MHz). If the one-shot timer ran out (over 65535 cycles), the edge
; is always a start: a free-running timer wraps every 65 ms, and a stray edge
; followed by a gap of seconds then read as a bit and broke the next byte.
; A 1571 sends one fast-serial byte on SRQ (8 edges 7 us apart) after Meatloaf
; sends bytes and then addresses it; this rule keeps that burst harmless.
;   >= 768      start of a new byte (also drops a partial one)
;   300 .. 767  a 1    (400 us = 394 / 409 cycles)
;   <  300      a 0    (200 us = 197 / 205 cycles)
; The handler costs ~160 cycles per edge with the KERNAL dispatch, and a VIC
; bad line can delay it ~43 more, so edges must be well over 200 cycles
; apart: at 60 us units FLAG merged edges and nearly every byte was lost.
; While receiving, the KERNAL's 60 Hz timer IRQ is off: its keyboard scan
; would hold off the FLAG IRQ far longer than a bit. The main loop prints the
; bytes from a ring buffer and watches RUN/STOP itself.
; The KERNAL holds CLK low after a reset until its first serial operation, so
; the program releases ATN, CLK and DATA first: a device can then be the bus
; master (Meatloaf's "iec dump/write/copy") while this listens.
; -----------------------------------------------------------------------------

CIA1_PRA  = $DC00
CIA2_PRA  = $DD00             ; bits 3-5: ATN, CLK, DATA out (1 = pull low)
CIA1_PRB  = $DC01
CIA1_TBLO = $DC06
CIA1_TBHI = $DC07
CIA1_ICR  = $DC0D
CIA1_CRB  = $DC0F
CINV      = $0314             ; KERNAL IRQ vector
IRQ_EXIT  = $EA81             ; pull Y, X, A and RTI
CHROUT    = $FFD2
NDX       = $C6               ; keyboard buffer count
COLOR     = $0286             ; current text colour
SCREEN    = $0400
COLRAM    = $D800
PCOL      = 35                ; "nnn%" at row 0, columns 35-38
PROGRESS  = $01               ; IEC_SRQ_PROGRESS (lib/bus/iec/IECSrqTx.h)

THRESH_1_LO  = <300            ; 300 = $012C: a 1 at or above
START_HI     = 3                ; delta high byte >= 3 (768 cycles): a start

.segment "CODE"

start:
        sei
        lda CIA2_PRA            ; release the serial bus
        and #%11000111
        sta CIA2_PRA
        lda CINV
        sta oldirq
        lda CINV+1
        sta oldirq+1
        lda #<irq
        sta CINV
        lda #>irq
        sta CINV+1

        lda #$7F                ; all CIA1 interrupts off, clear pending
        sta CIA1_ICR
        lda CIA1_ICR

        lda #$FF                ; timer B: one-shot from $FFFF, restarted at
        sta CIA1_TBLO           ; every edge; running out means a long gap
        sta CIA1_TBHI
        lda #$19                ; start, one-shot, force load, count phi2
        sta CIA1_CRB

        lda #0
        sta state
        sta pflag
        sta head
        sta tail
        lda #$90                ; FLAG interrupt on
        sta CIA1_ICR
        cli

        ldx #0
banner: lda msg,x
        beq loop
        jsr CHROUT
        inx
        bne banner

loop:   ldx tail
        cpx head
        beq stop
        lda buf,x
        inc tail
        jsr handle
        jmp loop

stop:   lda #$7F                ; RUN/STOP: column 7, row 7
        sta CIA1_PRA
        lda CIA1_PRB
        and #$80
        bne loop

        sei
        lda #$7F
        sta CIA1_ICR
        lda CIA1_ICR
        lda #$00                ; stop timer B
        sta CIA1_CRB
        lda oldirq
        sta CINV
        lda oldirq+1
        sta CINV+1
        lda #$81                ; KERNAL timer A interrupt back on
        sta CIA1_ICR
        lda #0
        sta NDX
        cli
        rts

; A PROGRESS byte means the next one is a percentage (iec dump/write/copy):
; it goes to the top right corner as "nnn%". Anything else is printed.
handle: ldx pflag
        beq notp
        ldx #0
        stx pflag
        jmp percent
notp:   cmp #PROGRESS
        bne show
        sta pflag
        rts

percent:
        ldx #'0'                ; hundreds
p100:   cmp #100
        bcc p100d
        sbc #100
        inx
        bne p100
p100d:  cpx #'0'
        bne p100s
        ldx #' '                ; no leading zero
p100s:  stx SCREEN+PCOL
        ldy #'0'                ; tens
p10:    cmp #10
        bcc p10d
        sbc #10
        iny
        bne p10
p10d:   cpy #'0'
        bne p10s
        cpx #' '
        bne p10s
        ldy #' '
p10s:   sty SCREEN+PCOL+1
        ora #'0'                ; ones
        sta SCREEN+PCOL+2
        lda #'%'
        sta SCREEN+PCOL+3
        lda COLOR               ; current text colour, so it is not blue on blue
        ldx #3
pcol:   sta COLRAM+PCOL,x
        dex
        bpl pcol
        rts

; Print a byte: text and RETURN as they are, a control code ($00-$1F,
; $80-$9F) as "$hh " - a progress percentage is mostly control codes, and
; $1F would turn the text blue on the blue background.
show:   cmp #$0D
        beq out
        cmp #$20
        bcc hex
        cmp #$80
        bcc out
        cmp #$A0
        bcc hex
out:    jmp CHROUT

hex:    pha
        lda #'$'
        jsr CHROUT
        pla
        pha
        lsr
        lsr
        lsr
        lsr
        jsr nyb
        pla
        and #$0F
        jsr nyb
        lda #' '
        jmp CHROUT

nyb:    cmp #10                 ; 0-9 -> "0"-"9", 10-15 -> "a"-"f" (shows as A-F)
        bcc dig
        adc #6                  ; carry is set: +7
dig:    adc #'0'
        jmp CHROUT

; -----------------------------------------------------------------------------
irq:    lda CIA1_ICR            ; reading acknowledges; bit 1 = timer B ran out
        tax
        and #$10
        beq done

rd:     lda CIA1_TBHI           ; read hi, lo, hi again: lo may have wrapped
        ldy CIA1_TBLO
        cmp CIA1_TBHI
        bne rd
        sta nowhi
        lda #$19                ; restart from $FFFF: start, one-shot, force load
        sta CIA1_CRB

        txa                     ; more than 65535 cycles since the last edge:
        and #$02                ; a start, whatever the timer says
        bne begin

        tya                     ; elapsed = $FFFF - timer
        eor #$FF
        sta dlo
        lda nowhi
        eor #$FF
        tay                     ; Y = elapsed high byte

        lda state               ; 0 = waiting for a start pulse
        beq begin
        cpy #START_HI
        bcs begin
        cpy #1                  ; carry = the bit
        bne hi02                ; delta < 256 or >= 512: carry is already the bit
        lda dlo
        cmp #THRESH_1_LO        ; 256..511: a 1 from 300 up
hi02:   ror shift               ; bit 0 first: after 8 it is in place
        dec state
        bne done
        ldx head                ; a whole byte
        lda shift
        sta buf,x
        inc head
        jmp done

begin:  lda #8
        sta state
done:   jmp IRQ_EXIT

; -----------------------------------------------------------------------------
.segment "RODATA"
msg:    .byte $93, "srq receiver - run/stop to quit", $0D, 0

.segment "BSS"
oldirq: .res 2
state:  .res 1
shift:  .res 1
nowhi:  .res 1
dlo:    .res 1
pflag:  .res 1
head:   .res 1
tail:   .res 1
buf:    .res 256
