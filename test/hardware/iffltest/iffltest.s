; Copyright (c) 2026 Gennaro Tortone
; SPDX-License-Identifier: MIT

; iffltest: measures the timing window of the N0SDOS IFFL transfer (Sky Shark)
; on a Meatloaf drive.
;
; The program does what the loader of Sky Shark does, with its own routines
; copied cycle for cycle: it uploads the same drive code ($0500-$077F, M-E
; $075A), so Meatloaf takes it for N0SDOS IFFL, and asks for file 0 of
; IFFLDATA, whose bytes are known: byte i is (i AND $FF) XOR ((i >> 8) * $35).
; Every byte is compared and the wrong ones are counted.
;
; Before each round "TIM" and a number of us go in the drive RAM at $07FC:
; Meatloaf moves all of its times by that much (n0sdos_iffl.cpp). Each value
; from -8 to +8 is tried twice: with the screen off, as the loader of Sky
; Shark does, and with 8 sprites on too, which make the computer late.
;
; Only for Meatloaf: the drive code needs the tables of the scanner of
; N0SDOS (track and sector of each file), which only Meatloaf does without.
;
; Build: make (cc65 and python3). The disk is iffltest.d64.

        .setcpu "6502"

LISTEN  = $FFB1
SECOND  = $FF93
CIOUT   = $FFA8
UNLSN   = $FFAE
SETLFS  = $FFBA
SETNAM  = $FFBD
OPEN    = $FFC0
CLOSE   = $FFC3
CHROUT  = $FFD2
GETIN   = $FFE4

STATUS  = $90
FA      = $BA                   ; last device
PALNTSC = $02A6                 ; 0: NTSC

CIA2A   = $DD00
CIA2DDR = $DD02
SCROLY  = $D011
SPENA   = $D015
YXPAND  = $D017
EXTCOL  = $D020

DATA_LEN = 32768                ; bytes of data in file 0

; zero page, unused without the cassette and RS-232
ERR     = $F7                   ; wrong bytes, 2
CNT     = $F9                   ; bytes still to come, 2
LO      = $FB                   ; i AND $FF
HV      = $FC                   ; (i >> 8) * $35
PTR     = $FD                   ; 2
BITS    = $A7                   ; used by the command routine, as in Sky Shark
NUM     = $22                   ; number to print, 2 (BASIC temporaries)
NUMTMP  = $24
NUMOUT  = $25                   ; digits printed

        .export __LOADADDR__ = $0801
        .segment "LOADADDR"
        .word   __LOADADDR__

        .segment "EXEHDR"
        .word   @next, 10       ; 10 SYS2061
        .byte   $9E, "2061", 0
@next:  .word   0

        .code

start:  lda     FA
        cmp     #8
        bcs     @dev
        lda     #8
@dev:   sta     dev

        lda     PALNTSC         ; as the loader of Sky Shark: one cycle more
        bne     @pal            ; on NTSC
        lda     #$A5            ; LDA zp
        sta     r_ntsc
@pal:
        ldx     #<t_title
        ldy     #>t_title
        jsr     print

        jsr     open_data
        lda     STATUS
        beq     @found
        ldx     #<t_nofile
        ldy     #>t_nofile
        jmp     print

@found: lda     #<-8
        sta     shift

@round: lda     #5              ; tries
        sta     tries
@try:   jsr     pause
        lda     #0
        sta     STATUS
        jsr     setup
        lda     STATUS
        beq     @run
        dec     tries
        bne     @try
        ldx     #<t_nodev
        ldy     #>t_nodev
        jmp     print

@run:   lda     #0              ; screen off
        jsr     run_test
        lda     ERR
        sta     err_a
        lda     ERR+1
        sta     err_a+1
        lda     #0              ; the same file again, from the same loader
        jsr     run_test
        lda     ERR
        sta     err_b
        lda     ERR+1
        sta     err_b+1
        lda     #1              ; and with 8 sprites
        jsr     run_test
        jsr     print_row

        inc     shift
        lda     shift
        cmp     #9
        bne     @round

        ldx     #<t_done
        ldy     #>t_done
        jmp     print

; -----------------------------------------------------------------------------
; About 1/4 s. The loader of the drive is still running and ends when ATN is
; pulled: Meatloaf can be late to answer it, as it writes its log after each
; file, and the KERNAL gives up after 1 ms ("Device not present")
pause:  lda     $A2             ; jiffy clock
        clc
        adc     #15
:       cmp     $A2
        bne     :-
        rts

; -----------------------------------------------------------------------------
; OPEN 2,dev,0,"IFFLDATA": it becomes the last file opened, the one that the
; drive code takes the files from
open_data:
        lda     #t_name_end - t_name
        ldx     #<t_name
        ldy     #>t_name
        jsr     SETNAM
        lda     #2
        ldx     dev
        ldy     #0
        jsr     SETLFS
        jsr     OPEN
        lda     #2
        jmp     CLOSE

; -----------------------------------------------------------------------------
; The drive code, the tables (file 0 at block 0, offset 0), the times, M-E
setup:  lda     #<drive_code
        sta     PTR
        lda     #>drive_code
        sta     PTR+1
        lda     #$00
        sta     mw_lo
        lda     #$05
        sta     mw_hi
@code:  jsr     mw32
        lda     STATUS
        bne     @fail
        clc
        lda     PTR
        adc     #32
        sta     PTR
        bcc     :+
        inc     PTR+1
:       lda     mw_hi
        cmp     #$07
        bne     @code
        lda     mw_lo
        cmp     #$80
        bne     @code

        ; block numbers ($0400, $0480) and offsets ($0780): all 0
        lda     #<zeros
        sta     PTR
        lda     #>zeros
        sta     PTR+1
        lda     #$00
        sta     mw_lo
        lda     #$04
        sta     mw_hi
@table: jsr     mw32_same
        lda     mw_hi
        cmp     #$05
        bne     @table
        lda     #$80
        sta     mw_lo
        lda     #$07
        sta     mw_hi
@offs:  jsr     mw32_same
        lda     mw_lo
        cmp     #$E0
        bne     @offs

        lda     shift           ; the last 32 bytes end with "TIM" and it
        sta     tim_shift
        lda     #<tim_block
        sta     PTR
        lda     #>tim_block
        sta     PTR+1
        jsr     mw32

        ldx     #<me_cmd        ; M-E $075A
        ldy     #>me_cmd
        lda     #me_end - me_cmd
        jmp     command

@fail:  rts

; M-W of 32 bytes from PTR to mw_lo/mw_hi, which go 32 bytes on
mw32:   jsr     mw_open
        ldy     #0
:       lda     (PTR),y
        jsr     CIOUT
        iny
        cpy     #32
        bne     :-
        jsr     UNLSN
        clc
        lda     mw_lo
        adc     #32
        sta     mw_lo
        bcc     :+
        inc     mw_hi
:       rts

; the same, from the same 32 bytes each time
mw32_same:
        jmp     mw32

mw_open:
        lda     dev
        jsr     LISTEN
        lda     #$6F
        jsr     SECOND
        lda     #$4D            ; "M-W" in PETSCII
        jsr     CIOUT
        lda     #'-'
        jsr     CIOUT
        lda     #$57
        jsr     CIOUT
        lda     mw_lo
        jsr     CIOUT
        lda     mw_hi
        jsr     CIOUT
        lda     #32
        jmp     CIOUT

; A bytes at X/Y to the command channel
command:
        stx     PTR
        sty     PTR+1
        sta     cmd_len
        lda     dev
        jsr     LISTEN
        lda     #$6F
        jsr     SECOND
        ldy     #0
:       lda     (PTR),y
        jsr     CIOUT
        iny
        cpy     cmd_len
        bne     :-
        jmp     UNLSN

; -----------------------------------------------------------------------------
; A = 0: screen off; 1: and 8 sprites. ERR = wrong bytes
run_test:
        sta     mode
        sei
        lda     CIA2A           ; video bank, given back at the end
        and     #$03
        sta     bank
        lda     SCROLY
        and     #$EF
        sta     SCROLY
        lda     mode
        beq     @nospr
        ldx     #15
:       lda     sprite_pos,x
        sta     $D000,x
        dex
        bpl     :-
        lda     #0
        sta     $D010
        lda     #$FF
        sta     YXPAND
        sta     SPENA
@nospr:
        jsr     xfer

        lda     bank
        sta     CIA2A
        lda     #0
        sta     SPENA
        sta     YXPAND
        lda     SCROLY
        ora     #$10
        sta     SCROLY
        cli
        rts

; File 0: the position of its first byte (4), its size as a counter, the data
xfer:   lda     #0
        sta     ERR
        sta     ERR+1
:       bit     CIA2A           ; as the loader of Sky Shark ($4CF6): after a
        bvc     :-              ; file the drive holds CLK until it is ready
        jsr     send_cmd        ; A = 0: file 0
        ldx     #$07            ; as the loader of Sky Shark
:       dex
        bne     :-

        jsr     recv
        cmp     #4
        jsr     count
        jsr     recv
        cmp     #<(65536 - DATA_LEN)
        jsr     count
        jsr     recv
        cmp     #>(65536 - DATA_LEN)
        jsr     count

        lda     #0
        sta     LO
        sta     HV
        lda     #<DATA_LEN
        sta     CNT
        lda     #>DATA_LEN
        sta     CNT+1
@byte:  jsr     recv
        eor     LO
        eor     HV
        beq     @ok
        inc     ERR
        bne     @ok
        inc     ERR+1
@ok:    inc     LO
        bne     @next
        lda     HV
        clc
        adc     #$35
        sta     HV
@next:  lda     CNT
        bne     :+
        dec     CNT+1
:       dec     CNT
        lda     CNT
        ora     CNT+1
        bne     @byte
        rts

; Z = 0 after a CMP: one more wrong byte
count:  beq     :+
        inc     ERR
        bne     :+
        inc     ERR+1
:       rts

; -----------------------------------------------------------------------------
; From the loader of Sky Shark ($4C96): the number of a file to the drive.
; It pulls DATA and waits for CLK, then bit 7 first: CLK low is a 1, DATA low
; a 0, both low is the answer of the drive
send_cmd:
        ldy     #$1F
        sty     CIA2DDR
        ldy     #$3F
@w1:    cpy     CIA2A
        bcc     @w1
        sty     CIA2DDR
        sta     BITS
        lda     #$1F
        ldx     #$08
        ldy     #$3F
@bit:   asl     BITS
        bcc     @send
        lda     #$2F
@send:  cpy     CIA2A
        bcs     @send
        sta     CIA2DDR
        lda     #$1F
@ack:   cpy     CIA2A
        bcc     @ack
        sty     CIA2DDR
        dex
        bne     @bit
        rts

; From the loader of Sky Shark ($4BF5), cycle for cycle: a byte from the drive.
; When CLK is released, DATA low for 8 cycles, then the lines are read 14,
; 22, 30 and 38 cycles after that edge, two bits each time
recv:   bit     CIA2A
        bvc     recv
        cmp     ($C1,x)
        cmp     ($C1,x)
        nop
        lda     #$20
        sta     CIA2A
        tax
        and     #$DF
        sta     CIA2A
r_ntsc: lda     #$EA            ; LDA $EA on NTSC: one cycle more
        lda     CIA2A
        lsr     a
        lsr     a
        eor     CIA2A
        lsr     a
        lsr     a
        eor     CIA2A
        lsr     a
        lsr     a
        eor     CIA2A
        sta     EXTCOL
        stx     EXTCOL
        rts

; -----------------------------------------------------------------------------
print_row:
        lda     shift
        bmi     @neg
        lda     #'+'
        jsr     CHROUT
        lda     shift
        jmp     @num
@neg:   lda     #'-'
        jsr     CHROUT
        lda     shift
        eor     #$FF
        clc
        adc     #1
@num:   tax
        lda     #0
        jsr     print_uint
        lda     #' '
        jsr     CHROUT
        lda     shift           ; one column more for one digit
        cmp     #<-9
        bcs     :+
        cmp     #10
        bcc     :+
        jmp     @cols
:       lda     #' '
        jsr     CHROUT
@cols:  lda     err_a+1
        ldx     err_a
        jsr     print_num
        lda     err_b+1
        ldx     err_b
        jsr     print_num
        lda     ERR+1
        ldx     ERR
        jsr     print_num
        lda     #13
        jmp     CHROUT

; A/X in a column of 8
print_num:
        pha
        txa
        pha
        ldy     #7              ; digits: one space less for each
        tsx
        lda     $0102,x         ; high
        cmp     #>10000
        bcc     :+
        bne     @d5
        lda     $0101,x
        cmp     #<10000
        bcc     :+
@d5:    dey
:       tsx
        lda     $0102,x
        cmp     #>1000
        bcc     :+
        bne     @d4
        lda     $0101,x
        cmp     #<1000
        bcc     :+
@d4:    dey
:       tsx
        lda     $0102,x
        bne     @d3
        lda     $0101,x
        cmp     #100
        bcc     :+
@d3:    dey
:       tsx
        lda     $0102,x
        bne     @d2
        lda     $0101,x
        cmp     #10
        bcc     @pad
@d2:    dey
@pad:   lda     #' '
:       jsr     CHROUT
        dey
        bne     :-
        pla
        tax
        pla
        jmp     print_uint

; A (high), X (low) unsigned, in decimal without leading zeros
print_uint:
        sta     NUM+1
        stx     NUM
        lda     #0
        sta     NUMOUT          ; nothing printed yet
        ldy     #4              ; 10000, 1000, 100, 10, 1
@digit: ldx     #'0'
@sub:   lda     NUM             ; NUM -= power while it does not go below 0
        sec
        sbc     pow_lo,y
        sta     NUMTMP
        lda     NUM+1
        sbc     pow_hi,y
        bcc     @out
        sta     NUM+1
        lda     NUMTMP
        sta     NUM
        inx
        bne     @sub
@out:   txa
        cpy     #0              ; the units always
        beq     @put
        cmp     #'0'
        bne     @put
        ldx     NUMOUT
        beq     @next
@put:   jsr     CHROUT
        inc     NUMOUT
@next:  dey
        bpl     @digit
        rts

pow_lo: .byte   <1, <10, <100, <1000, <10000
pow_hi: .byte   >1, >10, >100, >1000, >10000

; X/Y: text ending with 0
print:  stx     PTR
        sty     PTR+1
        ldy     #0
:       lda     (PTR),y
        beq     :+
        jsr     CHROUT
        iny
        bne     :-
:       rts

; -----------------------------------------------------------------------------
        .rodata

t_title:
        ; lower case set: the text shows as written here
        .byte   147, 14, "iffltest - N0SDOS IFFL timing", 13
        .byte   "Wrong bytes of 32768, times moved", 13
        .byte   "by Meatloaf (us)", 13, 13
        .byte   "us   Scr.off   Again Sprites", 13, 0
t_nofile:
        .byte   13, "IFFLDATA not found", 13, 0
t_nodev:
        .byte   13, "Device not present", 13, 0
t_done:
        .byte   13, "Done.", 13, 0
t_name: .byte   "iffldata"      ; PETSCII IFFLDATA
t_name_end:

me_cmd: .byte   $4D, '-', $45, $5A, $07     ; "M-E" $075A
me_end:

sprite_pos:                     ; 4 sprites on the same lines, twice
        .byte   40, 60, 90, 60, 140, 60, 190, 60
        .byte   40, 160, 90, 160, 140, 160, 190, 160

drive_code:                     ; N0SDOS IFFL V1.4, from Sky Shark
        .incbin "n0sdos_drive.bin"

zeros:  .res    32, 0

        .data

tim_block:
        .res    28, 0
        .byte   $54, $49, $4D   ; "TIM" in ASCII, as Meatloaf compares it
tim_shift:
        .byte   0

dev:    .byte   8
shift:  .byte   0
mode:   .byte   0
bank:   .byte   0
err_a:  .word   0
err_b:  .word   0
mw_lo:  .byte   0
mw_hi:  .byte   0
cmd_len: .byte  0
tries:  .byte   0
