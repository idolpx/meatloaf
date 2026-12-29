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
; Meatloaf moves all of its times by that much (n0sd0s_iffl.cpp). Each value
; from -8 to +8 is tried three times: with the screen off, as the loader of
; Sky Shark does, a second time from the same loader, and with 8 sprites on
; too, which make the computer late. That is key 1.
;
; Key 2 runs the endurance test instead: the file again and again from one
; loader, screen off, 100 times with the times as they are (3.2 MB), then 30
; times with -1 and +1 us. For each round with wrong bytes the first one is
; printed: where it is, what came and what was expected. RUN/STOP ends it.
;
;
; Key 3 loads the files of Sky Shark itself, as the game does after key D in
; its menu: 10, 0, 11, 1, 2 and 7, with its drive code and its tables, and a
; pause after each block of 254 bytes, where the game decrunches. The sum of
; each file is compared with the one that Meatloaf logs. It needs the program
; on a copy of the disk of Sky Shark: make skyshark SKYSHARK=<its d64>.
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
TALK    = $FFB4
TKSA    = $FF96
ACPTR   = $FFA5
UNTLK   = $FFAB
GETIN   = $FFE4
STOP    = $FFE1

STATUS  = $90
FA      = $BA                   ; last device
PALNTSC = $02A6                 ; 0: NTSC

CIA2A   = $DD00
CIA2DDR = $DD02
SCROLY  = $D011
RASTER  = $D012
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
SUM     = $26                   ; sum of a file of Sky Shark, 2 (BASIC)
RAND    = $28                   ; random number for the pauses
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

        ldx     #<t_menu
        ldy     #>t_menu
        jsr     print
@key:   jsr     GETIN
        cmp     #'3'
        bne     :+
        jmp     skyshark
:       cmp     #'1'
        beq     @data
        cmp     #'2'
        bne     @key
@data:  pha
        jsr     open_data
        pla
        ldx     STATUS
        beq     @found
        ldx     #<t_nofile
        ldy     #>t_nofile
        jmp     print

@found: cmp     #'2'
        bne     :+
        jmp     endure
:
        ldx     #<t_head
        ldy     #>t_head
        jsr     print

        lda     #<-8
        sta     shift

@round: jsr     prepare
        beq     @run
        jmp     no_dev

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
; The drive code and the times of shift, a few times if the drive does not
; answer. Z = 1 when it is running
prepare:
        lda     #5              ; tries
        sta     tries
@try:   jsr     pause
        lda     #0
        sta     STATUS
        jsr     setup
        lda     STATUS
        beq     @ok
        dec     tries
        bne     @try
        lda     #1
@ok:    rts

no_dev: ldx     #<t_nodev
        ldy     #>t_nodev
        jmp     print

; -----------------------------------------------------------------------------
; Endurance test: for each entry of end_shift, end_rounds rounds from one loader
endure: ldx     #0
@shift: stx     ent
        lda     end_shift,x
        sta     shift
        lda     end_rounds,x
        sta     left
        lda     #0
        sta     round
        sta     total
        sta     total+1
        sta     bad
        sta     lines

        lda     #13
        jsr     CHROUT
        ldx     #<t_shift
        ldy     #>t_shift
        jsr     print
        jsr     print_shift
        lda     #','
        jsr     CHROUT
        lda     #' '
        jsr     CHROUT
        ldx     left
        lda     #0
        jsr     print_uint
        ldx     #<t_rounds
        ldy     #>t_rounds
        jsr     print

        jsr     prepare
        beq     @round
        jmp     no_dev

@round: inc     round
        lda     #0              ; screen off
        jsr     run_test
        lda     ERR
        ora     ERR+1
        bne     @wrong
        lda     #'.'
        jsr     CHROUT
        jmp     @next

@wrong: inc     bad
        clc                     ; total += ERR, up to 65535
        lda     total
        adc     ERR
        sta     total
        lda     total+1
        adc     ERR+1
        sta     total+1
        bcc     :+
        lda     #$FF
        sta     total
        sta     total+1
:       lda     lines
        cmp     #MAX_LINES
        bcc     :+
        lda     #'*'            ; no more room: only a mark
        jsr     CHROUT
        jmp     @next
:       inc     lines
        jsr     print_wrong

@next:  jsr     STOP
        beq     @end
        dec     left
        beq     :+
        jmp     @round

:       jsr     print_total
        ldx     ent
        inx
        cpx     #end_rounds - end_shift
        beq     :+
        jmp     @shift
:       ldx     #<t_done
        ldy     #>t_done
        jmp     print

@end:   jsr     print_total
        ldx     #<t_stop
        ldy     #>t_stop
        jmp     print

; "rN: X wrong, first at PPPP: GG for EE"
print_wrong:
        lda     #13
        jsr     CHROUT
        lda     #'r'
        jsr     CHROUT
        ldx     round
        lda     #0
        jsr     print_uint
        lda     #':'
        jsr     CHROUT
        lda     #' '
        jsr     CHROUT
        lda     ERR+1
        ldx     ERR
        jsr     print_uint
        ldx     #<t_first
        ldy     #>t_first
        jsr     print
        lda     has_first
        bne     :+
        ldx     #<t_head_err    ; only the 4 bytes before the data
        ldy     #>t_head_err
        jsr     print
        jmp     @cr
:       sec                     ; position = DATA_LEN - bytes still to come
        lda     #<DATA_LEN
        sbc     first_cnt
        tax
        lda     #>DATA_LEN
        sbc     first_cnt+1
        jsr     print_hex
        txa
        jsr     print_hex
        lda     #':'
        jsr     CHROUT
        lda     #' '
        jsr     CHROUT
        lda     first_got
        jsr     print_hex
        ldx     #<t_for
        ldy     #>t_for
        jsr     print
        lda     first_got
        eor     first_xor
        jsr     print_hex
@cr:    lda     #13
        jmp     CHROUT

; "Wrong bytes: T in B rounds of R"
print_total:
        lda     #13
        jsr     CHROUT
        ldx     #<t_total
        ldy     #>t_total
        jsr     print
        lda     total+1
        ldx     total
        jsr     print_uint
        ldx     #<t_in
        ldy     #>t_in
        jsr     print
        ldx     bad
        lda     #0
        jsr     print_uint
        ldx     #<t_of
        ldy     #>t_of
        jsr     print
        ldx     round
        lda     #0
        jsr     print_uint
        lda     #13
        jmp     CHROUT

; A as two hex digits
print_hex:
        pha
        lsr     a
        lsr     a
        lsr     a
        lsr     a
        jsr     @digit
        pla
        and     #$0F
@digit: cmp     #10
        bcc     :+
        adc     #'a' - '0' - 10 - 1     ; carry is set
:       adc     #'0'
        jmp     CHROUT

; -----------------------------------------------------------------------------
; Sky Shark: its IFFL file, its drive code and tables, then rounds of its files
skyshark:
        lda     #1              ; the pauses at random, never 0
        sta     RAND
        lda     #t_ss_name_end - t_ss_name
        ldx     #<t_ss_name
        ldy     #>t_ss_name
        jsr     SETNAM
        lda     #2
        ldx     dev
        ldy     #0
        jsr     SETLFS
        jsr     OPEN
        lda     #2
        jsr     CLOSE
        jsr     drive_status    ; the drive says whether it found the file
        bcc     :+
        ldx     #<t_ss_nofile
        ldy     #>t_ss_nofile
        jmp     print

:       lda     #SS_ROUNDS
        sta     left
        lda     #0
        sta     round
        sta     bad
        sta     lines
        ldx     #<t_ss_head
        ldy     #>t_ss_head
        jsr     print

        lda     #5              ; tries
        sta     tries
@try:   jsr     pause
        lda     #0
        sta     STATUS
        jsr     ss_setup
        lda     STATUS
        beq     @round
        dec     tries
        bne     @try
        jmp     no_dev

@round: inc     round
        lda     #2              ; screen off, the files of Sky Shark
        jsr     run_test
        lda     ss_bad
        bpl     @wrong
        lda     #'.'
        jsr     CHROUT
        jmp     @next

@wrong: inc     bad
        lda     lines
        cmp     #MAX_LINES
        bcc     :+
        lda     #'*'
        jsr     CHROUT
        jmp     @next
:       inc     lines
        jsr     ss_print_wrong

@next:  jsr     STOP
        beq     @end
        dec     left
        bne     @round
@end:   lda     #13
        jsr     CHROUT
        ldx     #<t_ss_total
        ldy     #>t_ss_total
        jsr     print
        ldx     bad
        lda     #0
        jsr     print_uint
        ldx     #<t_of
        ldy     #>t_of
        jsr     print
        ldx     round
        lda     #0
        jsr     print_uint
        lda     #13
        jsr     CHROUT
        ldx     #<t_done
        ldy     #>t_done
        jmp     print

; "rN: file F sum SSSS for EEEE"
ss_print_wrong:
        lda     #13
        jsr     CHROUT
        lda     #'r'
        jsr     CHROUT
        ldx     round
        lda     #0
        jsr     print_uint
        ldx     #<t_ss_file
        ldy     #>t_ss_file
        jsr     print
        ldx     ss_bad
        lda     ss_files,x
        tax
        lda     #0
        jsr     print_uint
        ldx     #<t_ss_sum
        ldy     #>t_ss_sum
        jsr     print
        lda     ss_got+1
        jsr     print_hex
        lda     ss_got
        jsr     print_hex
        ldx     #<t_for
        ldy     #>t_for
        jsr     print
        ldx     ss_bad
        lda     ss_sum_hi,x
        jsr     print_hex
        ldx     ss_bad
        lda     ss_sum_lo,x
        jsr     print_hex
        lda     #13
        jmp     CHROUT

; The drive code, the tables of Sky Shark (block and offset of each file, as
; the game writes them), M-E $075A
ss_setup:
        lda     #<drive_code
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

        lda     #<ss_blocks     ; $0400: blocks, low
        sta     PTR
        lda     #>ss_blocks
        sta     PTR+1
        lda     #$00
        sta     mw_lo
        lda     #$04
        sta     mw_hi
        jsr     mw32
        lda     #<zeros         ; the rest and $0480 (blocks, high): 0
        sta     PTR
        lda     #>zeros
        sta     PTR+1
:       jsr     mw32
        lda     mw_hi
        cmp     #$05
        bne     :-

        lda     #<ss_offsets    ; $0780: offsets
        sta     PTR
        lda     #>ss_offsets
        sta     PTR+1
        lda     #$80
        sta     mw_lo
        lda     #$07
        sta     mw_hi
        jsr     mw32
        lda     #<zeros
        sta     PTR
        lda     #>zeros
        sta     PTR+1
:       jsr     mw32
        lda     mw_hi
        cmp     #$08
        bne     :-

        ldx     #<me_cmd        ; M-E $075A
        ldy     #>me_cmd
        lda     #me_end - me_cmd
        jmp     command

@fail:  rts

; The error channel of the drive: C = 1 unless it starts with 0 (00, OK)
drive_status:
        lda     #0
        sta     STATUS
        lda     dev
        jsr     TALK
        lda     #$6F            ; channel 15
        jsr     TKSA
        lda     STATUS
        bne     @bad
        jsr     ACPTR           ; first digit
        pha
:       lda     STATUS          ; the rest, up to the end
        bne     :+
        jsr     ACPTR
        jmp     :-
:       jsr     UNTLK
        pla
        cmp     #'0'
        bne     @bad
        clc
        rts
@bad:   jsr     UNTLK
        sec
        rts

; One round: each file of ss_files, its sum compared. ss_bad = $FF if all are
; right, else the entry of the first wrong one, its sum in ss_got
ss_round:
        lda     #$FF
        sta     ss_bad
        ldx     #0
@file:  stx     ss_ent
        lda     ss_files,x
        jsr     ss_xfer
        ldx     ss_ent
        lda     SUM
        cmp     ss_sum_lo,x
        bne     :+
        lda     SUM+1
        cmp     ss_sum_hi,x
        beq     @ok
:       lda     ss_bad
        bpl     @ok
        stx     ss_bad
        lda     SUM
        sta     ss_got
        lda     SUM+1
        sta     ss_got+1
@ok:    jsr     ss_pause        ; the rest of the decrunching
        ldx     ss_ent
        inx
        cpx     #ss_files_end - ss_files
        bne     @file
        rts

; File A as the loader of Sky Shark takes it ($4C96-$4CF6): the command, the
; position of the data in its buffer, the size as a counter, then the bytes
; up to the end of each buffer, a block at a time, decrunched in between.
; SUM = sum of the counter and of the bytes, as Meatloaf logs it
ss_xfer:
        pha
:       bit     CIA2A           ; $4CF6: the drive holds CLK until it is ready
        bvc     :-
        pla
        jsr     send_cmd
        ldx     #$07
:       dex
        bne     :-
        jsr     recv            ; position in the buffer
        tay
        jsr     recv            ; counter, low
        sta     CNT
        sta     SUM
        jsr     recv            ; counter, high
        sta     CNT+1
        sta     SUM+1
        lda     SUM
        clc
        adc     SUM+1
        sta     SUM
        lda     #0
        adc     #0
        sta     SUM+1
@byte:  jsr     recv            ; $4C49
        clc
        adc     SUM
        sta     SUM
        bcc     :+
        inc     SUM+1
:       inc     CNT             ; $4C58: the last byte takes it to 0
        bne     :+
        inc     CNT+1
        beq     @end
:       iny
        bne     @byte
        jsr     ss_pause        ; the buffer is full: decrunched
        ldy     #2              ; $4C25: the next blocks from 2
        jmp     @byte
@end:   rts

; 0 to 15 ms, at random (the game decrunches about that long)
ss_pause:
        lda     RAND            ; Galois LFSR, 8 bits
        lsr     a
        bcc     :+
        eor     #$B8
:       sta     RAND
        and     #$0F
        beq     @done
        tay
@ms:    ldx     #196            ; 196 * 5 cycles, about 1 ms
:       dex
        bne     :-
        dey
        bne     @ms
@done:  rts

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
        ; Screen off as the loader of Sky Shark does it ($4AD6): on raster line 0.
        ; The VIC looks at the DEN bit on line $30 only, so if it goes off later
        ; the bad lines go on to the end of the frame, and each of them stops
        ; the CPU for 40 cycles, in the middle of a byte too
:       lda     RASTER
        bne     :-
        bit     SCROLY          ; line 0, not 256
        bmi     :-
        lda     SCROLY
        and     #$EF
        sta     SCROLY
        lda     mode
        beq     @nospr
        cmp     #2
        bne     :+
        jsr     ss_round
        jmp     @after
:       ldx     #15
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

@after: lda     bank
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
        sta     has_first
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
        sta     got
        eor     LO
        eor     HV
        beq     @ok
        ldx     has_first       ; the first wrong byte: where, what came
        bne     @inc
        inc     has_first
        sta     first_xor
        lda     got
        sta     first_got
        lda     CNT
        sta     first_cnt
        lda     CNT+1
        sta     first_cnt+1
@inc:   inc     ERR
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
        jsr     print_shift
        jmp     after_shift

; shift with its sign
print_shift:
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
        jmp     print_uint

after_shift:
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
        .byte   "by Meatloaf (us)", 13, 13, 0
t_head: .byte   "us   Scr.off   Again Sprites", 13, 0
t_menu: .byte   "1: table  2: endurance  3: Sky Shark", 13, 0
t_ss_name:                      ; -SKY SHARK 100%- as in the directory
        .byte   $2D, $53, $4B, $59, $20, $53, $48, $41
        .byte   $52, $4B, $20, $31, $30, $30, $25, $2D
t_ss_name_end:
t_ss_nofile:
        .byte   13, "No -SKY SHARK 100%- on this disk:", 13
        .byte   "use iffltest_skyshark.d64", 13, 0
t_ss_head:
        .byte   13, "Sky Shark: files 10 0 11 1 2 7", 13, 0
t_ss_file:
        .byte   ": file ", 0
t_ss_sum:
        .byte   " sum ", 0
t_ss_total:
        .byte   "Rounds with a wrong file: ", 0
t_shift:
        .byte   "Times moved by ", 0
t_rounds:
        .byte   " rounds", 13, 0
t_first:
        .byte   " wrong, first ", 0
t_head_err:
        .byte   "in the header", 0
t_for:  .byte   " for ", 0
t_total:
        .byte   "Wrong bytes: ", 0
t_in:   .byte   " in ", 0
t_of:   .byte   " rounds of ", 0
t_stop: .byte   "Stopped.", 13, 0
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

; Sky Shark: the tables of its IFFL file, as it writes them to the drive,
; and the files it loads after key D, with the sums that Meatloaf logs
SS_ROUNDS = 50
ss_blocks:
        .byte   $00, $5B, $60, $70, $88, $A2, $B3, $CF, $D1, $D3, $D5, $EE
        .res    20, 0
ss_offsets:
        .byte   $00, $50, $73, $BA, $E1, $8D, $44, $06, $8C, $E4, $7C, $12
        .res    20, 0
ss_files:
        .byte   10, 0, 11, 1, 2, 7
ss_files_end:
ss_sum_lo:
        .byte   <$A02F, <$9D7B, <$3224, <$7001, <$6B3B, <$FBD1
ss_sum_hi:
        .byte   >$A02F, >$9D7B, >$3224, >$7001, >$6B3B, >$FBD1
ss_ent: .byte   0
ss_bad: .byte   0
ss_got: .word   0

; endurance test
MAX_LINES = 12                  ; rounds with wrong bytes printed in full
end_shift:
        .byte   0, <-1, 1
end_rounds:
        .byte   100, 30, 30
ent:    .byte   0               ; entry of end_shift
left:   .byte   0               ; rounds still to run
round:  .byte   0
total:  .word   0               ; wrong bytes, up to 65535
bad:    .byte   0               ; rounds with wrong bytes
lines:  .byte   0
got:    .byte   0
has_first:
        .byte   0
first_cnt:
        .word   0               ; CNT at the first wrong byte
first_got:
        .byte   0
first_xor:
        .byte   0
