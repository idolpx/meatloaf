// Meatloaf - A Commodore 64/128 multi-device emulator
// https://github.com/idolpx/meatloaf
// Copyright(C) 2026 James Johnston
//
// Meatloaf is free software : you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// Meatloaf is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with Meatloaf. If not, see <http://www.gnu.org/licenses/>.

// Chat64 cartridge replacement. The official client still speaks the
// ESP32 command bytes. This file answers those commands with Meatloaf
// HTTP and a sequential config file.
// The official source leaves the virtual variable segment current, so
// switch back before emitting code.
.segment Default
// Kick .text defaults to screen codes. petscii_upper emits the ASCII bytes
// this backend compares, posts, and stores.
.encoding "petscii_upper"

.label ML_ZP      = $22
.label ML_ZP2     = $24
.label ML_TMP     = $26
.label ML_HTTP    = $c000
.label ML_DEC     = $c800
.label ML_BODY    = $ca00
.label ML_USERS   = $ce00
.label ML_CFG     = $8600
.label ML_IN      = $8700

ml_out:
    sta ml_save_a
    stx ml_save_x
    sty ml_save_y
    jsr ml_boot
    lda ml_save_a
    ldx ml_collect
    bne ml_out_data
    sta ml_cmd
    jsr ml_need_bufs
    sta ml_expect
    lda #0
    sta ml_got
    sta ml_in_len
    lda ml_expect
    beq ml_out_dispatch
    lda #1
    sta ml_collect
    jmp ml_out_done

ml_out_data:
    lda ml_save_a
    cmp #128
    bne ml_out_store
    inc ml_got
    lda ml_got
    cmp ml_expect
    bcs ml_out_last
    lda #129
    jmp ml_out_store
ml_out_last:
    lda #0
    sta ml_collect
    lda #128
ml_out_store:
    ldx ml_in_len
    cpx #250
    bcs ml_out_maybe_dispatch
    sta ML_IN,x
    inc ml_in_len
ml_out_maybe_dispatch:
    lda ml_collect
    bne ml_out_done
    lda ml_got
    cmp ml_expect
    bcc ml_out_done
ml_out_dispatch:
    jsr ml_dispatch
ml_out_done:
    lda ml_save_a
    ldx ml_save_x
    ldy ml_save_y
    rts

ml_in:
    jsr ml_boot
    lda ml_present
    beq ml_in_no
    lda #128
    rts
ml_in_no:
    lda #0
    rts

ml_boot:
    lda ml_booted
    bne ml_boot_rts
    lda #1
    sta ml_booted
    jsr ml_defaults
    jsr ml_detect
    lda ml_present
    beq ml_boot_rts
    jsr ml_load_cfg
    jsr ml_read_mac
    jsr ml_read_version
    jsr ml_wifi_mark
ml_boot_rts:
    rts

ml_need_bufs:
    lda ml_cmd
    cmp #252
    beq ml_need_3
    cmp #240
    beq ml_need_2
    cmp #253
    beq ml_need_1
    cmp #252
    beq ml_need_3
    cmp #246
    beq ml_need_1
    cmp #245
    beq ml_need_1
    cmp #244
    beq ml_need_1
    cmp #242
    beq ml_need_1
    cmp #235
    beq ml_need_1
    lda #0
    rts
ml_need_1:
    lda #1
    rts
ml_need_2:
    lda #2
    rts
ml_need_3:
    lda #3
    rts

ml_dispatch:
    lda #0
    sta RXINDEX
    sta RXFULL
    lda #128
    sta RXBUFFER
    lda ml_present
    bne ml_dispatch_go
    jsr ml_reply_empty
    rts
ml_dispatch_go:
    lda ml_cmd
    cmp #254
    bne !+
    jmp ml_cmd_poll_pub
!:  cmp #247
    bne !+
    jmp ml_cmd_poll_priv
!:  cmp #253
    bne !+
    jmp ml_cmd_send
!:  cmp #249
    bne !+
    jmp ml_cmd_result
!:  cmp #248
    bne !+
    jmp ml_cmd_wifi
!:  cmp #251
    bne !+
    jmp ml_cmd_wifi_fields
!:  cmp #252
    bne !+
    jmp ml_cmd_wifi_save
!:  cmp #243
    bne !+
    jmp ml_cmd_account
!:  cmp #240
    bne !+
    jmp ml_cmd_account_save
!:  cmp #244
    bne !+
    jmp ml_cmd_reset
!:  cmp #246
    bne !+
    jmp ml_cmd_set_server
!:  cmp #238
    bne !+
    jmp ml_cmd_connect
!:  cmp #237
    bne !+
    jmp ml_cmd_connect_result
!:  cmp #236
    bne !+
    jmp ml_cmd_config
!:  cmp #235
    bne !+
    jmp ml_cmd_set_status
!:  cmp #234
    bne !+
    jmp ml_cmd_users_first
!:  cmp #233
    bne !+
    jmp ml_cmd_users_next
!:  cmp #241
    bne !+
    jmp ml_cmd_pmcount
!:  cmp #239
    bne !+
    jmp ml_cmd_update
!:  cmp #245
    bne !+
    jmp ml_cmd_present
!:  cmp #232
    bne !+
    jmp ml_cmd_admin_check
!:  cmp #231
    bne !+
    jmp ml_cmd_admin_text
!:  cmp #242
    bne !+
    jmp ml_cmd_doupdate
!:  jsr ml_reply_empty
    rts

// ---------------------------------------------------------------------------
// Replies
// ---------------------------------------------------------------------------
ml_reply_empty:
    lda #128
    sta RXBUFFER
    lda #0
    sta RXINDEX
    lda #2
    sta RXFULL
    rts

ml_reply_begin:
    lda #0
    sta ml_rx_len
    rts

ml_reply_byte:
    ldx ml_rx_len
    cpx #250
    bcs ml_reply_byte_rts
    sta RXBUFFER,x
    inc ml_rx_len
ml_reply_byte_rts:
    rts

ml_reply_end:
    lda #128
    jsr ml_reply_byte
    lda ml_rx_len
    sta RXINDEX
    lda RXBUFFER
    cmp #128
    bne ml_reply_full
    lda #2
    sta RXFULL
    rts
ml_reply_full:
    lda #1
    sta RXFULL
    rts

ml_reply_ascii:
    // A/Y = pointer to ASCII, zero terminated. Converts to screen codes.
    sta ML_ZP
    sty ML_ZP+1
    ldy #0
ml_reply_ascii_loop:
    lda (ML_ZP),y
    beq ml_reply_ascii_done
    jsr ml_ascii_screen
    jsr ml_reply_byte
    iny
    bne ml_reply_ascii_loop
ml_reply_ascii_done:
    rts

ml_reply_raw:
    sta ML_ZP
    sty ML_ZP+1
    ldy #0
ml_reply_raw_loop:
    lda (ML_ZP),y
    beq ml_reply_raw_done
    jsr ml_reply_byte
    iny
    bne ml_reply_raw_loop
ml_reply_raw_done:
    rts

ml_ascii_screen:
    cmp #129
    bcs ml_ascii_screen_rts
    tax
    lda ml_ascii_to_screen,x
ml_ascii_screen_rts:
    rts

ml_screen_ascii:
    cmp #129
    bcs ml_screen_ascii_rts
    tax
    lda ml_screen_to_ascii,x
ml_screen_ascii_rts:
    rts

// ---------------------------------------------------------------------------
// Commands
// ---------------------------------------------------------------------------
ml_cmd_present:
    jsr ml_reply_begin
    jsr ml_reply_end
    rts

ml_cmd_result:
    jsr ml_reply_begin
    lda ml_send_error
    jsr ml_reply_byte
    lda #0
    sta ml_send_error
    jsr ml_reply_end
    rts

ml_cmd_update:
    jsr ml_reply_begin
    jsr ml_reply_end
    rts

ml_cmd_doupdate:
    jsr ml_reply_begin
    jsr ml_reply_end
    rts

ml_cmd_wifi:
    jsr ml_wifi_query
    jsr ml_reply_begin
    lda ml_wifi_up
    beq ml_cmd_wifi_down
    lda #149
    jsr ml_reply_byte
    lda ml_wifi_ip
    beq ml_cmd_wifi_plain
    lda #<ml_wifi_ip
    ldy #>ml_wifi_ip
    jsr ml_same_zero_ip
    bcs ml_cmd_wifi_plain
    lda #<ml_txt_wifi_ip
    ldy #>ml_txt_wifi_ip
    jsr ml_reply_ascii
    lda #<ml_wifi_ip
    ldy #>ml_wifi_ip
    jsr ml_reply_ascii
    jmp ml_cmd_wifi_done
ml_cmd_wifi_plain:
    lda #<ml_txt_wifi
    ldy #>ml_txt_wifi
    jsr ml_reply_ascii
    jmp ml_cmd_wifi_done
ml_cmd_wifi_down:
    lda #146
    jsr ml_reply_byte
    lda #<ml_txt_wifi_down
    ldy #>ml_txt_wifi_down
    jsr ml_reply_ascii
ml_cmd_wifi_done:
    jsr ml_reply_end
    rts

ml_cmd_wifi_fields:
    jsr ml_wifi_query
    jsr ml_wifi_mark
    jsr ml_reply_begin
    lda #<ml_wifi_ssid
    ldy #>ml_wifi_ssid
    jsr ml_reply_ascii
    lda #129
    jsr ml_reply_byte
    // Meatloaf does not return the saved password.
    lda #129
    jsr ml_reply_byte
    lda #<ml_time
    ldy #>ml_time
    jsr ml_reply_ascii
    jsr ml_reply_end
    rts

ml_cmd_wifi_save:
    jsr ml_split_in
    lda ml_field2
    sta ML_ZP
    lda ml_field2+1
    sta ML_ZP+1
    lda #<ml_time
    ldy #>ml_time
    jsr ml_copy_z
    jsr ml_save_cfg
    lda ml_field0
    sta ML_ZP
    lda ml_field0+1
    sta ML_ZP+1
    jsr ml_trim_z
    lda ml_field1
    sta ML_ZP
    lda ml_field1+1
    sta ML_ZP+1
    jsr ml_trim_z
    lda ml_field0
    sta ML_ZP
    lda ml_field0+1
    sta ML_ZP+1
    ldy #0
    lda (ML_ZP),y
    beq ml_cmd_wifi_save_done
    lda #<ml_wifi_enable
    ldy #>ml_wifi_enable
    jsr ml_dev30_cmd
    jsr ml_wifi_build_connect
    lda #<ml_wifi_cmd
    ldy #>ml_wifi_cmd
    jsr ml_dev30_cmd
    jsr ml_wifi_query
    lda ml_wifi_up
    beq ml_cmd_wifi_save_done
    jsr ml_detect_http
ml_cmd_wifi_save_done:
    jsr ml_reply_empty
    rts

ml_cmd_config:
    jsr ml_wifi_query
    jsr ml_wifi_mark
    jsr ml_reply_begin
    lda #<ml_configured
    ldy #>ml_configured
    jsr ml_reply_ascii
    lda #129
    jsr ml_reply_byte
    lda #<ml_server
    ldy #>ml_server
    jsr ml_reply_ascii
    lda #129
    jsr ml_reply_byte
    jsr ml_read_version
    lda #<ml_version
    ldy #>ml_version
    jsr ml_reply_ascii
    jsr ml_reply_end
    rts

ml_cmd_set_status:
    jsr ml_in_to_ascii
    lda #<ml_configured
    ldy #>ml_configured
    jsr ml_copy_ascii_in
    jsr ml_save_cfg
    jsr ml_reply_empty
    rts

ml_cmd_set_server:
    jsr ml_in_to_ascii
    jsr ml_trim_in
    lda #<ml_server
    ldy #>ml_server
    jsr ml_copy_ascii_in
    lda #0
    sta ml_lastpub
    sta ml_lastpriv
    jsr ml_save_cfg
    jsr ml_reply_empty
    rts

ml_cmd_account:
    jsr ml_get_reg
    jsr ml_reply_begin
    lda #<ml_mac
    ldy #>ml_mac
    jsr ml_reply_ascii
    lda #129
    jsr ml_reply_byte
    lda #<ml_regid
    ldy #>ml_regid
    jsr ml_reply_ascii
    lda #129
    jsr ml_reply_byte
    lda #<ml_nick
    ldy #>ml_nick
    jsr ml_reply_ascii
    lda #129
    jsr ml_reply_byte
    lda ml_regstatus
    jsr ml_ascii_screen
    jsr ml_reply_byte
    jsr ml_reply_end
    rts

ml_cmd_account_save:
    jsr ml_split_in
    lda ml_field0
    sta ML_ZP
    lda ml_field0+1
    sta ML_ZP+1
    jsr ml_zlen
    cmp #16
    bne ml_account_save_done
    lda #<ml_regid
    ldy #>ml_regid
    jsr ml_copy_field0
    lda ml_field1
    sta ML_ZP
    lda ml_field1+1
    sta ML_ZP+1
    lda #<ml_nick
    ldy #>ml_nick
    jsr ml_copy_z
    jsr ml_nick_spaces
    jsr ml_save_cfg
ml_account_save_done:
    jsr ml_reply_empty
    rts

ml_cmd_reset:
    jsr ml_defaults
    jsr ml_save_cfg
    jsr ml_reply_empty
    rts

ml_cmd_connect:
    jsr ml_do_connect
    jsr ml_reply_empty
    rts

ml_cmd_connect_result:
    jsr ml_reply_begin
    lda ml_conn_color
    jsr ml_reply_byte
    lda #<ml_conn_text
    ldy #>ml_conn_text
    jsr ml_reply_ascii
    jsr ml_reply_end
    rts

ml_cmd_users_first:
    lda #0
    sta ml_userpage
    jmp ml_cmd_users_next

ml_cmd_users_next:
    jsr ml_fetch_users
    jsr ml_reply_begin
    lda #<ML_HTTP
    ldy #>ML_HTTP
    jsr ml_reply_raw_http
    jsr ml_reply_end
    inc ml_userpage
    rts

ml_reply_raw_http:
    // HTTP body may contain zeros? user list uses spaces. Stop at 0 or end.
    ldy #0
ml_reply_raw_http_loop:
    lda ML_HTTP,y
    beq ml_reply_raw_http_done
    cmp #13
    beq ml_reply_raw_http_done
    jsr ml_ascii_screen
    jsr ml_reply_byte
    iny
    bne ml_reply_raw_http_loop
ml_reply_raw_http_done:
    rts

ml_cmd_pmcount:
    jsr ml_reply_begin
    lda #156
    jsr ml_reply_byte
    lda ml_pmcount
    bne ml_pmcount_some
    lda #<ml_txt_nopm
    ldy #>ml_txt_nopm
    jsr ml_reply_ascii
    jmp ml_pmcount_done
ml_pmcount_some:
    lda #<ml_txt_pm
    ldy #>ml_txt_pm
    jsr ml_reply_ascii
    lda ml_pmcount
    cmp #10
    bcc ml_pmcount_digit
    lda #1
    jsr ml_digit
    lda ml_pmcount
    sec
    sbc #10
ml_pmcount_digit:
    jsr ml_digit
    lda #<ml_txt_pm2
    ldy #>ml_txt_pm2
    jsr ml_reply_ascii
ml_pmcount_done:
    jsr ml_reply_end
    rts

ml_digit:
    clc
    adc #'0'
    jsr ml_ascii_screen
    jsr ml_reply_byte
    rts

ml_cmd_admin_check:
    jsr ml_fetch_admin
    lda ml_admin_got
    beq ml_admin_none
    jsr ml_reply_begin
    lda #1
    jsr ml_reply_byte
    jsr ml_reply_end
    rts
ml_admin_none:
    jsr ml_reply_empty
    rts

ml_cmd_admin_text:
    jsr ml_reply_begin
    lda #<ml_admin
    ldy #>ml_admin
    jsr ml_reply_raw
    jsr ml_reply_end
    lda #0
    sta ml_admin_got
    rts

ml_admin_print:
    jsr ml_boot
    lda #231
    sta ml_cmd
    jsr ml_cmd_admin_text
    ldx #0
ml_admin_print_loop:
    lda RXBUFFER,x
    cmp #128
    beq ml_admin_print_done
    jsr $ffd2
    inx
    bne ml_admin_print_loop
ml_admin_print_done:
    rts

ml_cmd_poll_pub:
    lda #0
    sta ml_msgtype
    jmp ml_cmd_poll

ml_cmd_poll_priv:
    lda #1
    sta ml_msgtype

ml_cmd_poll:
    lda ml_urgent
    beq ml_poll_fetch
    jsr ml_show_urgent
    rts
ml_poll_fetch:
    jsr ml_fetch_messages
    lda ml_have_msg
    bne ml_poll_have
    jsr ml_reply_empty
    rts
ml_poll_have:
    jsr ml_reply_begin
    ldx #0
ml_poll_copy:
    lda ML_DEC,x
    jsr ml_reply_byte
    inx
    cpx ml_dec_len
    bne ml_poll_copy
    jsr ml_reply_end
    rts

ml_show_urgent:
    jsr ml_reply_begin
    lda #1
    jsr ml_reply_byte
    lda #143
    jsr ml_reply_byte
    lda ml_urgent_color
    jsr ml_reply_byte
    lda #<ml_urgent_text
    ldy #>ml_urgent_text
    jsr ml_reply_ascii
    jsr ml_reply_end
    lda #0
    sta ml_urgent
    rts

ml_cmd_send:
    jsr ml_build_send
    lda ml_send_error
    bne ml_send_done
    jsr ml_post_message
    lda ml_http_ok
    bne ml_send_done
    lda #1
    sta ml_send_error
    lda #<ml_txt_sendfail
    ldy #>ml_txt_sendfail
    jsr ml_set_urgent_red
ml_send_done:
    jsr ml_reply_empty
    rts

// ---------------------------------------------------------------------------
// Chat send encoding
// ---------------------------------------------------------------------------
ml_build_send:
    lda #0
    sta ml_recip
    sta ml_send_error
    sta ML_BODY
    // TXBUFFER starts with a colour byte. '@' is screen code 0.
    lda ML_IN+1
    cmp #0
    bne ml_build_public
    jsr ml_parse_recipient
    lda ml_send_error
    bne ml_build_rts
ml_build_public:
    ldx #0
    ldy #0
    lda ml_recip
    beq ml_build_loop
    // private: keep the leading colour, then the text after "@name "
    lda ML_IN
    jsr ml_screen_ascii
    cmp #129
    bcc ml_build_priv_text
    jsr ml_append_color
ml_build_priv_text:
    ldx ml_msg_start
ml_build_loop:
    lda ML_IN,x
    cmp #128
    beq ml_build_finish
    jsr ml_screen_ascii
    cmp #129
    bcc ml_build_plain
    jsr ml_append_color
    jmp ml_build_next
ml_build_plain:
    sta ML_BODY,y
    iny
ml_build_next:
    inx
    cpx #200
    bne ml_build_loop
ml_build_finish:
    lda #0
    sta ML_BODY,y
    sty ml_body_len
ml_build_rts:
    rts

ml_append_color:
    pha
    lda #'['
    sta ML_BODY,y
    iny
    pla
    jsr ml_byte_dec
    lda #']'
    sta ML_BODY,y
    iny
    rts

ml_byte_dec:
    // write A as decimal, no leading zeros, Y index
    sta ml_tmp_a
    lda #0
    sta ml_dec_started
    lda ml_tmp_a
    ldx #100
    jsr ml_dec_digit
    lda ml_tmp_a
    ldx #10
    jsr ml_dec_digit
    lda ml_tmp_a
    clc
    adc #'0'
    sta ML_BODY,y
    iny
    rts

ml_dec_digit:
    stx ml_tmp_x
    ldx #0
ml_dec_digit_loop:
    cmp ml_tmp_x
    bcc ml_dec_digit_done
    sec
    sbc ml_tmp_x
    inx
    bne ml_dec_digit_loop
ml_dec_digit_done:
    sta ml_tmp_a
    cpx #0
    bne ml_dec_digit_put
    lda ml_dec_started
    beq ml_dec_digit_rts
ml_dec_digit_put:
    lda #1
    sta ml_dec_started
    txa
    clc
    adc #'0'
    sta ML_BODY,y
    iny
ml_dec_digit_rts:
    rts

ml_parse_recipient:
    // ML_IN screen codes, first is color or '@'
    ldx #2
    ldy #0
ml_parse_recip_loop:
    lda ML_IN,x
    cmp #32
    beq ml_parse_recip_space
    cmp #128
    beq ml_parse_recip_done
    jsr ml_screen_ascii
    sta ml_recip,y
    iny
    inx
    cpy #14
    bne ml_parse_recip_loop
ml_parse_recip_space:
    inx
ml_parse_recip_done:
    stx ml_msg_start
    lda #0
    sta ml_recip,y
    jsr ml_user_known
    bcs ml_parse_recip_ok
    lda #1
    sta ml_send_error
    lda #<ml_txt_unknown
    ldy #>ml_txt_unknown
    jsr ml_set_urgent_red
    rts
ml_parse_recip_ok:
    // rebuild body as @name plus rest, handled by caller after this returns
    // Shift: leave ML_IN and set ml_recip. Caller ml_build_public starts at 0.
    // Rewrite ML_IN to ASCII "@name rest" for the encoder? Encoder expects screen codes.
    // Keep screen codes and skip recipient in the encoder instead.
    rts

ml_set_urgent_red:
    sta ml_urgent_ptr
    sty ml_urgent_ptr+1
    lda #146
    sta ml_urgent_color
    lda #1
    sta ml_urgent
    lda ml_urgent_ptr
    sta ML_ZP
    lda ml_urgent_ptr+1
    sta ML_ZP+1
    ldy #0
ml_urgent_copy:
    lda (ML_ZP),y
    sta ml_urgent_text,y
    beq ml_urgent_copy_done
    iny
    bne ml_urgent_copy
ml_urgent_copy_done:
    rts

// The encoder above starts at ML_IN[0]. For private messages the official
// firmware prefixes @name. Do that after recipient parse by rewriting ASCII body.
// ml_build_send calls ml_parse_recipient then ml_build_public from index 0,
// which would include the @name screen codes. That is acceptable: the server
// stores the text the user typed, and private routing uses recipientname.
// Official firmware strips the @name and sends recipient separately, and the
// stored message is the text after the name. Match that.

// ---------------------------------------------------------------------------
// HTTP
// ---------------------------------------------------------------------------
// Presence and WiFi state come from device 30. A WIFI reply means Meatloaf
// is on the bus even when it is not connected yet. HTTP is probed only after
// WIFI reports connected, so a board that is still offline is not treated
// as missing.
ml_detect:
    lda #0
    sta ml_present
    lda #8
    sta ml_device
    jsr ml_wifi_query
    lda ml_wifi_reply
    beq ml_detect_rts
    lda #1
    sta ml_present
    lda ml_wifi_up
    beq ml_detect_rts
    jsr ml_detect_http
ml_detect_rts:
    rts

ml_detect_http:
    lda #8
    sta ml_device
ml_detect_loop:
    lda #<ml_probe
    ldy #>ml_probe
    jsr ml_open_ascii
    bcc ml_detect_ok
    inc ml_device
    lda ml_device
    cmp #12
    bne ml_detect_loop
    lda #8
    sta ml_device
    rts
ml_detect_ok:
    jsr ml_close_http
    rts

ml_open_ascii:
    sta ML_ZP
    sty ML_ZP+1
    ldy #0
ml_open_copy:
    lda (ML_ZP),y
    beq ml_open_named
    jsr ml_ascii_petscii
    sta ml_name,y
    iny
    cpy #78
    bne ml_open_copy
ml_open_named:
    sty ml_name_len
    lda #2
    ldx ml_device
    ldy #2
    jsr $ffba
    lda ml_name_len
    ldx #<ml_name
    ldy #>ml_name
    jsr $ffbd
    jsr $ffc0
    bcs ml_open_fail
    jsr $ffb7
    and #$80
    bne ml_open_fail
    clc
    rts
ml_open_fail:
    jsr ml_close_http
    sec
    rts

ml_close_http:
    lda #2
    jsr $ffc3
    jsr $ffcc
    rts

ml_ascii_petscii:
    cmp #'A'
    bcc ml_ascii_petscii_low
    cmp #'Z'+1
    bcs ml_ascii_petscii_low
    clc
    adc #$80
    rts
ml_ascii_petscii_low:
    cmp #'a'
    bcc ml_ascii_petscii_rts
    cmp #'z'+1
    bcs ml_ascii_petscii_rts
    sec
    sbc #$20
ml_ascii_petscii_rts:
    rts

ml_http_post:
    // URL in ML_ZP already opened by caller path. Body ASCII at ML_BODY.
    lda #0
    sta ml_http_ok
    sta ML_HTTP
    jsr ml_cmd_c
    lda #<ml_txt_mpost
    ldy #>ml_txt_mpost
    jsr ml_write_ascii
    lda #<ml_txt_ctype
    ldy #>ml_txt_ctype
    jsr ml_write_ascii
    jsr ml_write_body
    lda #<ml_txt_s
    ldy #>ml_txt_s
    jsr ml_write_ascii
    lda #<ml_txt_status
    ldy #>ml_txt_status
    jsr ml_write_ascii
    jsr ml_read_status
    cmp #200
    bne ml_http_post_done
    lda #<ml_txt_rb
    ldy #>ml_txt_rb
    jsr ml_write_ascii
    jsr ml_read_http
    lda #1
    sta ml_http_ok
ml_http_post_done:
    jsr ml_close_http
    rts

ml_cmd_c:
    lda #<ml_txt_c
    ldy #>ml_txt_c
    jmp ml_write_ascii

ml_write_ascii:
    sta ML_ZP
    sty ML_ZP+1
    ldx #2
    jsr $ffc9
    ldy #0
ml_write_ascii_loop:
    lda (ML_ZP),y
    beq ml_write_ascii_cr
    jsr ml_ascii_petscii
    jsr $ffd2
    iny
    bne ml_write_ascii_loop
ml_write_ascii_cr:
    lda #13
    jsr $ffd2
    jsr $ffcc
    rts

ml_write_body:
    lda #<ML_BODY
    sta ml_body_ptr
    lda #>ML_BODY
    sta ml_body_ptr+1
    lda #0
    sta ml_body_first
ml_write_body_chunk:
    ldx #2
    jsr $ffc9
    lda ml_body_first
    bne ml_write_body_more
    lda #'b'
    jsr ml_petscii_out
    lda #' '
    jsr ml_petscii_out
    lda #1
    sta ml_body_first
    jmp ml_write_body_data
ml_write_body_more:
    lda #'b'
    jsr ml_petscii_out
    lda #'+'
    jsr ml_petscii_out
    lda #' '
    jsr ml_petscii_out
ml_write_body_data:
    ldy #0
ml_write_body_loop:
    sty ml_tmp_y
    ldy #0
    lda (ml_body_ptr),y
    ldy ml_tmp_y
    cmp #0
    beq ml_write_body_end
    jsr ml_ascii_petscii
    jsr $ffd2
    inc ml_body_ptr
    bne ml_write_body_next
    inc ml_body_ptr+1
ml_write_body_next:
    iny
    cpy #60
    bne ml_write_body_loop
    lda #13
    jsr $ffd2
    jsr $ffcc
    jmp ml_write_body_chunk
ml_write_body_end:
    lda #13
    jsr $ffd2
    jsr $ffcc
    lda #0
    sta ml_body_first
    rts

ml_petscii_out:
    jsr ml_ascii_petscii
    jmp $ffd2

ml_read_status:
    ldx #2
    jsr $ffc6
    ldy #0
ml_read_status_loop:
    jsr $ffcf
    cmp #13
    beq ml_read_status_done
    sta ml_status,y
    iny
    jsr $ffb7
    bne ml_read_status_done
    cpy #3
    bne ml_read_status_loop
ml_read_status_done:
    jsr $ffcc
    lda ml_status
    cmp #'2'
    bne ml_read_status_bad
    lda ml_status+1
    cmp #'0'
    bne ml_read_status_bad
    lda ml_status+2
    cmp #'0'
    bne ml_read_status_bad
    lda #200
    rts
ml_read_status_bad:
    lda #0
    rts

ml_read_http:
    ldx #2
    jsr $ffc6
    lda #<ML_HTTP
    sta ML_ZP
    lda #>ML_HTTP
    sta ML_ZP+1
    lda #0
    sta ml_http_len
    sta ml_http_len+1
ml_read_http_loop:
    jsr $ffcf
    ldy #0
    sta (ML_ZP),y
    inc ML_ZP
    bne ml_read_http_st
    inc ML_ZP+1
ml_read_http_st:
    jsr $ffb7
    bne ml_read_http_done
    inc ml_http_len
    bne ml_read_http_limit
    inc ml_http_len+1
ml_read_http_limit:
    lda ml_http_len+1
    cmp #7
    bcc ml_read_http_loop
ml_read_http_done:
    ldy #0
    lda #0
    sta (ML_ZP),y
    jsr $ffcc
    rts

ml_make_url:
    // append path at ML_ZP2 to http://server
    ldy #0
ml_make_url_http:
    lda ml_txt_http,y
    beq ml_make_url_server
    sta ml_url,y
    iny
    bne ml_make_url_http
ml_make_url_server:
    ldx #0
ml_make_url_server_loop:
    lda ml_server,x
    beq ml_make_url_path
    sta ml_url,y
    iny
    inx
    bne ml_make_url_server_loop
ml_make_url_path:
    ldx #0
ml_make_url_path_loop:
    lda (ML_ZP2),y
    // wrong: path pointer is ML_ZP2, index should be separate
    rts

// The path copier above is unfinished on purpose and replaced below.
ml_build_url:
    // ML_ZP2 = path ASCII
    ldy #0
ml_build_url_http:
    lda ml_txt_http,y
    sta ml_url,y
    beq ml_build_url_srv
    iny
    bne ml_build_url_http
ml_build_url_srv:
    ldx #0
ml_build_url_srv_loop:
    lda ml_server,x
    beq ml_build_url_path
    sta ml_url,y
    inx
    iny
    bne ml_build_url_srv_loop
ml_build_url_path:
    ldx #0
ml_build_url_path_loop:
    txa
    pha
    stx ml_tmp_x
    ldx #0
    lda (ML_ZP2,x)
    ldx ml_tmp_x
    cmp #0
    beq ml_build_url_pop
    sta ml_url,y
    inc ML_ZP2
    bne ml_build_url_next
    inc ML_ZP2+1
ml_build_url_next:
    pla
    iny
    bne ml_build_url_path_loop
    rts
ml_build_url_pop:
    pla
ml_build_url_done:
    lda #0
    sta ml_url,y
    rts

ml_post_path:
    // ML_ZP2 path, body already in ML_BODY
    jsr ml_build_url
    lda #<ml_url
    ldy #>ml_url
    jsr ml_open_ascii
    bcs ml_post_path_fail
    jsr ml_http_post
    rts
ml_post_path_fail:
    lda #0
    sta ml_http_ok
    sta ML_HTTP
    rts

// ---------------------------------------------------------------------------
// Server calls
// ---------------------------------------------------------------------------
ml_do_connect:
    lda #<ml_path_conn
    ldy #>ml_path_conn
    sta ML_ZP2
    sty ML_ZP2+1
    lda #<ml_body_conn
    ldy #>ml_body_conn
    jsr ml_copy_body_const
    jsr ml_post_path
    lda ml_http_ok
    beq ml_do_connect_err
    jsr ml_http_trim
    lda #<ml_txt_connected
    ldy #>ml_txt_connected
    jsr ml_http_equals
    bcc ml_do_connect_ok
    lda #<ml_txt_notconn
    ldy #>ml_txt_notconn
    jsr ml_http_equals
    bcc ml_do_connect_fail
    lda #146
    sta ml_conn_color
    lda #<ml_txt_noserver
    ldy #>ml_txt_noserver
    jsr ml_set_conn
    rts
ml_do_connect_ok:
    lda #149
    sta ml_conn_color
    lda #<ml_txt_connok
    ldy #>ml_txt_connok
    jsr ml_set_conn
    rts
ml_do_connect_fail:
    lda #146
    sta ml_conn_color
    lda #<ml_txt_connfail
    ldy #>ml_txt_connfail
    jsr ml_set_conn
    rts
ml_do_connect_err:
    lda #146
    sta ml_conn_color
    lda #<ml_txt_connerr
    ldy #>ml_txt_connerr
    jsr ml_set_conn
    rts

ml_set_conn:
    sta ML_ZP
    sty ML_ZP+1
    ldy #0
ml_set_conn_loop:
    lda (ML_ZP),y
    sta ml_conn_text,y
    beq ml_set_conn_done
    iny
    bne ml_set_conn_loop
ml_set_conn_done:
    rts

ml_get_reg:
    lda #'x'
    sta ml_regstatus
    jsr ml_form_reg
    lda #<ml_path_reg
    ldy #>ml_path_reg
    sta ML_ZP2
    sty ML_ZP2+1
    jsr ml_post_path
    lda ml_http_ok
    beq ml_get_reg_rts
    jsr ml_http_trim
    lda ML_HTTP
    cmp #'r'
    bne ml_get_reg_rts
    lda ML_HTTP+1
    cmp #'2'
    bne ml_get_reg_105
    lda #'r'
    sta ml_regstatus
    rts
ml_get_reg_105:
    lda ML_HTTP+2
    cmp #'5'
    bne ml_get_reg_104
    lda #'n'
    sta ml_regstatus
    rts
ml_get_reg_104:
    lda #'u'
    sta ml_regstatus
ml_get_reg_rts:
    rts

ml_fetch_users:
    jsr ml_form_users
    lda #<ml_path_users
    ldy #>ml_path_users
    sta ML_ZP2
    sty ML_ZP2+1
    jsr ml_post_path
    rts

ml_fetch_userlist:
    lda #<ml_body_list
    ldy #>ml_body_list
    jsr ml_copy_body_const
    jsr ml_form_append_reg_only
    lda #<ml_path_users
    ldy #>ml_path_users
    sta ML_ZP2
    sty ML_ZP2+1
    jsr ml_post_path
    ldy #0
ml_fetch_userlist_copy:
    lda ML_HTTP,y
    sta ML_USERS,y
    beq ml_fetch_userlist_done
    iny
    bne ml_fetch_userlist_copy
ml_fetch_userlist_done:
    rts

ml_user_known:
    jsr ml_fetch_userlist
    // lowercase recipient and search ML_USERS for name;
    ldx #0
ml_user_known_scan:
    lda ML_USERS,x
    beq ml_user_known_no
    ldy #0
ml_user_known_cmp:
    lda ml_recip,y
    beq ml_user_known_endname
    jsr ml_tolower
    sta ml_tmp_a
    lda ML_USERS,x
    jsr ml_tolower
    cmp ml_tmp_a
    bne ml_user_known_next
    inx
    iny
    bne ml_user_known_cmp
ml_user_known_endname:
    lda ML_USERS,x
    cmp #';'
    beq ml_user_known_yes
ml_user_known_next:
    lda ML_USERS,x
    beq ml_user_known_no
    inx
    cmp #';'
    bne ml_user_known_next
    jmp ml_user_known_scan
ml_user_known_yes:
    sec
    rts
ml_user_known_no:
    clc
    rts

ml_tolower:
    cmp #'A'
    bcc ml_tolower_rts
    cmp #'Z'+1
    bcs ml_tolower_rts
    clc
    adc #32
ml_tolower_rts:
    rts

ml_post_message:
    jsr ml_b64_body
    jsr ml_form_send
    lda #<ml_path_insert
    ldy #>ml_path_insert
    sta ML_ZP2
    sty ML_ZP2+1
    jsr ml_post_path
    rts

ml_fetch_messages:
    lda #0
    sta ml_have_msg
    jsr ml_form_read
    lda #<ml_path_read
    ldy #>ml_path_read
    sta ML_ZP2
    sty ML_ZP2+1
    jsr ml_post_path
    lda ml_http_ok
    beq ml_fetch_messages_rts
    jsr ml_parse_messages
ml_fetch_messages_rts:
    rts

ml_fetch_admin:
    lda ml_admin_got
    bne ml_fetch_admin_rts
    jsr ml_form_admin
    lda #<ml_path_admin
    ldy #>ml_path_admin
    sta ML_ZP2
    sty ML_ZP2+1
    jsr ml_post_path
    lda ml_http_ok
    beq ml_fetch_admin_rts
    jsr ml_parse_admin
ml_fetch_admin_rts:
    rts

// ---------------------------------------------------------------------------
// Forms
// ---------------------------------------------------------------------------
ml_form_clear:
    jsr ml_body_rewind
    rts

ml_form_add:
    // ML_ZP = ascii string. Body may be longer than 255 bytes.
    ldy #0
ml_form_add_loop:
    lda (ML_ZP),y
    beq ml_form_add_done
    jsr ml_body_put
    iny
    bne ml_form_add_loop
ml_form_add_done:
    jsr ml_body_close
    rts

ml_form_add_enc:
    // URL-encode ML_ZP into body
    ldy #0
ml_form_enc_loop:
    lda (ML_ZP),y
    beq ml_form_enc_done
    jsr ml_unreserved
    bcs ml_form_enc_plain
    lda (ML_ZP),y
    sty ml_tmp_y
    jsr ml_hex_byte_body
    ldy ml_tmp_y
    iny
    bne ml_form_enc_loop
ml_form_enc_plain:
    lda (ML_ZP),y
    jsr ml_body_put
    iny
    bne ml_form_enc_loop
ml_form_enc_done:
    jsr ml_body_close
    rts

ml_body_put:
    // append A to ML_BODY at the 16-bit form length
    sty ml_save_y
    ldy #0
    sta (ml_body_ptr),y
    inc ml_body_ptr
    bne ml_body_put_len
    inc ml_body_ptr+1
ml_body_put_len:
    inc ml_form_len
    bne ml_body_put_done
    inc ml_form_len+1
ml_body_put_done:
    ldy ml_save_y
    rts

ml_body_close:
    lda #0
    ldy #0
    sta (ml_body_ptr),y
    rts

ml_body_rewind:
    lda #<ML_BODY
    sta ml_body_ptr
    lda #>ML_BODY
    sta ml_body_ptr+1
    lda #0
    sta ml_form_len
    sta ml_form_len+1
    sta ML_BODY
    rts

ml_hex_byte_body:
    pha
    lda #'%'
    jsr ml_body_put
    pla
    pha
    lsr
    lsr
    lsr
    lsr
    jsr ml_hex_digit
    jsr ml_body_put
    pla
    and #$0f
    jsr ml_hex_digit
    jsr ml_body_put
    rts

ml_unreserved:
    cmp #'A'
    bcc ml_unres_digit
    cmp #'Z'+1
    bcc ml_unres_yes
    cmp #'a'
    bcc ml_unres_no
    cmp #'z'+1
    bcc ml_unres_yes
ml_unres_digit:
    cmp #'0'
    bcc ml_unres_no
    cmp #'9'+1
    bcc ml_unres_yes
    cmp #'-'
    beq ml_unres_yes
    cmp #'_'
    beq ml_unres_yes
    cmp #'.'
    beq ml_unres_yes
ml_unres_no:
    clc
    rts
ml_unres_yes:
    sec
    rts

ml_hex_byte:
    pha
    lda #'%'
    sta ML_BODY,y
    iny
    pla
    pha
    lsr
    lsr
    lsr
    lsr
    jsr ml_hex_digit
    sta ML_BODY,y
    iny
    pla
    and #$0f
    jsr ml_hex_digit
    sta ML_BODY,y
    iny
    rts

ml_hex_digit:
    cmp #10
    bcc ml_hex_digit_num
    clc
    adc #'A'-10
    rts
ml_hex_digit_num:
    clc
    adc #'0'
    rts

ml_copy_body_const:
    sta ML_ZP
    sty ML_ZP+1
    jsr ml_body_rewind
    ldy #0
ml_copy_body_loop:
    lda (ML_ZP),y
    beq ml_copy_body_done
    jsr ml_body_put
    iny
    bne ml_copy_body_loop
ml_copy_body_done:
    jsr ml_body_close
    rts

ml_form_reg:
    jsr ml_form_clear
    lda #<ml_k_macaddr
    ldy #>ml_k_macaddr
    jsr ml_form_key
    lda #<ml_mac
    ldy #>ml_mac
    jsr ml_form_val
    lda #<ml_k_regid
    ldy #>ml_k_regid
    jsr ml_form_key
    lda #<ml_regid
    ldy #>ml_regid
    jsr ml_form_val
    lda #<ml_k_nick
    ldy #>ml_k_nick
    jsr ml_form_key
    lda #<ml_nick
    ldy #>ml_nick
    jsr ml_form_val
    lda #<ml_k_version
    ldy #>ml_k_version
    jsr ml_form_key
    lda #<ml_txt_sw
    ldy #>ml_txt_sw
    jsr ml_form_val_last
    rts

ml_form_key:
    sta ML_ZP
    sty ML_ZP+1
    jsr ml_form_add
    rts

ml_form_val:
    sta ML_ZP
    sty ML_ZP+1
    jsr ml_form_add_enc
    lda #'&'
    jsr ml_body_put
    jsr ml_body_close
    rts

ml_form_val_last:
    sta ML_ZP
    sty ML_ZP+1
    jsr ml_form_add_enc
    rts

ml_form_users:
    jsr ml_form_clear
    lda #<ml_k_regid
    ldy #>ml_k_regid
    jsr ml_form_key
    lda #<ml_regid
    ldy #>ml_regid
    jsr ml_form_val
    lda #<ml_k_pagesize
    ldy #>ml_k_pagesize
    jsr ml_form_key
    lda #<ml_txt_15
    ldy #>ml_txt_15
    jsr ml_form_val
    lda #<ml_k_page
    ldy #>ml_k_page
    jsr ml_form_key
    lda ml_userpage
    clc
    adc #'0'
    sta ml_page_digit
    lda #0
    sta ml_page_digit+1
    lda #<ml_page_digit
    ldy #>ml_page_digit
    jsr ml_form_val
    lda #<ml_k_version
    ldy #>ml_k_version
    jsr ml_form_key
    lda #<ml_txt_2
    ldy #>ml_txt_2
    jsr ml_form_val_last
    rts

ml_form_append_reg_only:
    jsr ml_form_clear
    lda #<ml_k_regid
    ldy #>ml_k_regid
    jsr ml_form_key
    lda #<ml_regid
    ldy #>ml_regid
    jsr ml_form_val
    lda #<ml_k_call
    ldy #>ml_k_call
    jsr ml_form_key
    lda #<ml_txt_list
    ldy #>ml_txt_list
    jsr ml_form_val_last
    rts

ml_form_send:
    jsr ml_form_clear
    lda #<ml_k_sender
    ldy #>ml_k_sender
    jsr ml_form_key
    lda #<ml_nick
    ldy #>ml_nick
    jsr ml_form_val
    lda #<ml_k_retry
    ldy #>ml_k_retry
    jsr ml_form_key
    lda #<ml_txt_0
    ldy #>ml_txt_0
    jsr ml_form_val
    lda #<ml_k_regid
    ldy #>ml_k_regid
    jsr ml_form_key
    lda #<ml_regid
    ldy #>ml_regid
    jsr ml_form_val
    lda #<ml_k_recip
    ldy #>ml_k_recip
    jsr ml_form_key
    lda #<ml_recip
    ldy #>ml_recip
    jsr ml_form_val
    lda #<ml_k_message
    ldy #>ml_k_message
    jsr ml_form_key
    lda #<ML_DEC
    ldy #>ML_DEC
    jsr ml_form_val_last
    rts

ml_form_read:
    jsr ml_form_clear
    lda #<ml_k_mac
    ldy #>ml_k_mac
    jsr ml_form_key
    lda #<ml_mac
    ldy #>ml_mac
    jsr ml_form_val
    lda #<ml_k_regid
    ldy #>ml_k_regid
    jsr ml_form_key
    lda #<ml_regid
    ldy #>ml_regid
    jsr ml_form_val
    lda #<ml_k_lastmsg
    ldy #>ml_k_lastmsg
    jsr ml_form_key
    lda #<ml_lastpub
    ldy #>ml_lastpub
    jsr ml_form_val
    lda #<ml_k_lastpriv
    ldy #>ml_k_lastpriv
    jsr ml_form_key
    lda #<ml_lastpriv
    ldy #>ml_lastpriv
    jsr ml_form_val
    lda #<ml_k_prevpriv
    ldy #>ml_k_prevpriv
    jsr ml_form_key
    lda #<ml_lastpriv
    ldy #>ml_lastpriv
    jsr ml_form_val
    lda #<ml_k_type
    ldy #>ml_k_type
    jsr ml_form_key
    lda ml_msgtype
    bne ml_form_read_priv
    lda #<ml_txt_public
    ldy #>ml_txt_public
    jmp ml_form_read_type
ml_form_read_priv:
    lda #<ml_txt_private
    ldy #>ml_txt_private
ml_form_read_type:
    jsr ml_form_val
    lda #<ml_k_version
    ldy #>ml_k_version
    jsr ml_form_key
    lda #<ml_txt_sw
    ldy #>ml_txt_sw
    jsr ml_form_val
    lda #<ml_k_rom
    ldy #>ml_k_rom
    jsr ml_form_key
    lda #<ml_txt_rom
    ldy #>ml_txt_rom
    jsr ml_form_val
    lda #<ml_k_t
    ldy #>ml_k_t
    jsr ml_form_key
    lda #<ml_time
    ldy #>ml_time
    jsr ml_form_val_last
    rts

ml_form_admin:
    jsr ml_form_clear
    lda #<ml_k_regid
    ldy #>ml_k_regid
    jsr ml_form_key
    lda #<ml_regid
    ldy #>ml_regid
    jsr ml_form_val
    lda #<ml_k_line
    ldy #>ml_k_line
    jsr ml_form_key
    lda #<ml_txt_1
    ldy #>ml_txt_1
    jsr ml_form_val
    lda #<ml_k_last
    ldy #>ml_k_last
    jsr ml_form_key
    lda #<ml_lastsys
    ldy #>ml_lastsys
    jsr ml_form_val_last
    rts

// ---------------------------------------------------------------------------
// JSON message parse. Walk objects, keep the first new one.
// ---------------------------------------------------------------------------
ml_parse_messages:
    lda #<ML_HTTP
    sta ML_ZP
    lda #>ML_HTTP
    sta ML_ZP+1
ml_parse_find:
    ldy #0
ml_parse_find_loop:
    lda (ML_ZP),y
    beq ml_parse_none
    cmp #'{'
    beq ml_parse_object
    jsr ml_zp_inc
    jmp ml_parse_find
ml_parse_object:
    jsr ml_json_rowid
    jsr ml_json_is_new
    bcc ml_parse_skip
    jsr ml_json_message
    lda ml_have_msg
    beq ml_parse_skip
    jsr ml_store_rowid
    jsr ml_json_pm
    rts
ml_parse_skip:
    jsr ml_skip_object
    jmp ml_parse_find
ml_parse_none:
    jsr ml_json_pm
    rts

ml_zp_inc:
    inc ML_ZP
    bne ml_zp_inc_rts
    inc ML_ZP+1
ml_zp_inc_rts:
    rts

ml_skip_object:
    ldy #0
ml_skip_object_loop:
    lda (ML_ZP),y
    beq ml_skip_object_rts
    jsr ml_zp_inc
    cmp #'}'
    bne ml_skip_object_loop
ml_skip_object_rts:
    rts

ml_json_rowid:
    lda #<ml_key_rowid
    ldy #>ml_key_rowid
    jsr ml_json_find
    ldy #0
ml_json_rowid_copy:
    lda (ML_ZP2),y
    cmp #'"'
    beq ml_json_rowid_done
    cmp #','
    beq ml_json_rowid_done
    cmp #'}'
    beq ml_json_rowid_done
    sta ml_rowid,y
    iny
    cpy #11
    bne ml_json_rowid_copy
ml_json_rowid_done:
    lda #0
    sta ml_rowid,y
    rts

ml_json_is_new:
    lda ml_msgtype
    bne ml_json_is_new_priv
    lda #<ml_lastpub
    ldy #>ml_lastpub
    jmp ml_json_cmp_id
ml_json_is_new_priv:
    lda #<ml_lastpriv
    ldy #>ml_lastpriv
ml_json_cmp_id:
    sta ML_ZP2
    sty ML_ZP2+1
    ldy #0
ml_json_cmp_loop:
    lda ml_rowid,y
    cmp (ML_ZP2),y
    bne ml_json_cmp_diff
    lda ml_rowid,y
    beq ml_json_cmp_same
    iny
    bne ml_json_cmp_loop
ml_json_cmp_diff:
    sec
    rts
ml_json_cmp_same:
    clc
    rts

ml_store_rowid:
    lda ml_msgtype
    bne ml_store_priv
    ldx #0
ml_store_pub_loop:
    lda ml_rowid,x
    sta ml_lastpub,x
    beq ml_store_saved
    inx
    bne ml_store_pub_loop
ml_store_priv:
    ldx #0
ml_store_priv_loop:
    lda ml_rowid,x
    sta ml_lastpriv,x
    beq ml_store_saved
    inx
    bne ml_store_priv_loop
ml_store_saved:
    jsr ml_save_cfg
    rts

ml_json_pm:
    lda #<ml_key_pm
    ldy #>ml_key_pm
    jsr ml_json_find
    lda ML_ZP2
    ora ML_ZP2+1
    beq ml_json_pm_rts
    ldy #0
    lda (ML_ZP2),y
    sec
    sbc #'0'
    sta ml_pmcount
    iny
    lda (ML_ZP2),y
    cmp #'0'
    bcc ml_json_pm_rts
    cmp #'9'+1
    bcs ml_json_pm_rts
    lda ml_pmcount
    asl
    sta ml_tmp_a
    asl
    asl
    clc
    adc ml_tmp_a
    sta ml_pmcount
    lda (ML_ZP2),y
    sec
    sbc #'0'
    clc
    adc ml_pmcount
    sta ml_pmcount
ml_json_pm_rts:
    rts

ml_json_message:
    lda #<ml_key_message
    ldy #>ml_key_message
    jsr ml_json_find
    // Empty server object uses message "0".
    ldy #0
    lda (ML_ZP2),y
    cmp #'0'
    bne ml_json_msg_real
    iny
    lda (ML_ZP2),y
    beq ml_json_msg_empty
    cmp #'"'
    beq ml_json_msg_empty
ml_json_msg_real:
    // copy quoted base64 to ML_USERS temporarily
    ldy #0
    ldx #0
    lda (ML_ZP2),y
    cmp #'"'
    bne ml_json_msg_copy
    iny
ml_json_msg_copy:
    lda (ML_ZP2),y
    cmp #'"'
    beq ml_json_msg_copied
    sta ML_USERS,x
    iny
    inx
    bne ml_json_msg_copy
ml_json_msg_copied:
    lda #0
    sta ML_USERS,x
    jsr ml_b64_decode_users
    // decoded ASCII+colors in ML_DEC+1, prefix space, byte 0 = lines
    jsr ml_json_lines
    lda ml_lines
    sta ML_DEC
    ldx ml_dec_len
    beq ml_json_msg_len
    dex
    lda ML_DEC,x
    bne ml_json_msg_len
    stx ml_dec_len
ml_json_msg_len:
    ldx ml_dec_len
    inx
    stx ml_dec_len
    lda #1
    sta ml_have_msg
    rts
ml_json_msg_empty:
    lda #0
    sta ml_have_msg
    rts

ml_json_lines:
    lda #<ml_key_lines
    ldy #>ml_key_lines
    jsr ml_json_find
    ldy #0
    lda (ML_ZP2),y
    sec
    sbc #'0'
    sta ml_lines
    rts

ml_json_find:
    // find "key" in current object starting at ML_ZP, set ML_ZP2 to value
    sta ml_key_ptr
    sty ml_key_ptr+1
    lda ML_ZP
    sta ML_ZP2
    lda ML_ZP+1
    sta ML_ZP2+1
ml_json_find_loop:
    ldy #0
    lda (ML_ZP2),y
    beq ml_json_find_miss
    cmp #'}'
    beq ml_json_find_miss
    cmp #'"'
    bne ml_json_find_next
    jsr ml_json_key_match
    bcs ml_json_find_value
ml_json_find_next:
    inc ML_ZP2
    bne ml_json_find_loop
    inc ML_ZP2+1
    jmp ml_json_find_loop
ml_json_find_value:
    // ML_ZP2 points at the opening quote. Skip the key and its quotes.
ml_json_find_keyend:
    ldy #0
    lda (ML_ZP2),y
    jsr ml_zp2_inc
    cmp #'"'
    bne ml_json_find_keyend
ml_json_find_skip:
    ldy #0
    lda (ML_ZP2),y
    cmp #' '
    beq ml_json_find_skip_inc
    cmp #':'
    beq ml_json_find_skip_inc
    cmp #'"'
    bne ml_json_find_value_rts
ml_json_find_skip_inc:
    jsr ml_zp2_inc
    jmp ml_json_find_skip
ml_json_find_value_rts:
    rts
ml_json_find_miss:
    lda #0
    sta ML_ZP2
    sta ML_ZP2+1
    rts

ml_zp2_inc:
    inc ML_ZP2
    bne ml_zp2_inc_rts
    inc ML_ZP2+1
ml_zp2_inc_rts:
    rts

ml_json_key_match:
    lda ml_key_ptr
    sta ml_key_walk
    lda ml_key_ptr+1
    sta ml_key_walk+1
    // compare key chars after the opening quote
    ldy #1
ml_json_key_loop:
    sty ml_tmp_y
    ldy #0
    lda (ml_key_walk),y
    sta ml_tmp_a
    ldy ml_tmp_y
    lda (ML_ZP2),y
    cmp ml_tmp_a
    bne ml_json_key_no
    lda ml_tmp_a
    beq ml_json_key_yes
    iny
    inc ml_key_walk
    bne ml_json_key_loop
    inc ml_key_walk+1
    jmp ml_json_key_loop
ml_json_key_yes:
    // y now at closing quote if next is quote
    lda (ML_ZP2),y
    cmp #'"'
    bne ml_json_key_no
    sec
    rts
ml_json_key_no:
    clc
    rts

ml_parse_admin:
    // last~id~text
    lda ML_HTTP
    cmp #'0'
    bne ml_parse_admin_have
    lda ML_HTTP+1
    cmp #'~'
    beq ml_parse_admin_none
ml_parse_admin_have:
    // skip first field
    ldx #0
ml_parse_admin_skip1:
    lda ML_HTTP,x
    beq ml_parse_admin_none
    inx
    cmp #'~'
    bne ml_parse_admin_skip1
    ldy #0
ml_parse_admin_id:
    lda ML_HTTP,x
    cmp #'~'
    beq ml_parse_admin_text
    sta ml_lastsys,y
    inx
    iny
    bne ml_parse_admin_id
ml_parse_admin_text:
    lda #0
    sta ml_lastsys,y
    inx
    ldy #0
ml_parse_admin_copy:
    lda ML_HTTP,x
    sta ml_admin,y
    beq ml_parse_admin_copied
    inx
    iny
    bne ml_parse_admin_copy
ml_parse_admin_copied:
    lda #1
    sta ml_admin_got
    jsr ml_save_cfg
    rts
ml_parse_admin_none:
    lda #0
    sta ml_admin_got
    rts

// ---------------------------------------------------------------------------
// Base64
// ---------------------------------------------------------------------------
ml_b64_body:
    // encode ML_BODY ASCII including trailing NUL, result in ML_DEC
    lda #<ML_BODY
    sta ML_ZP
    lda #>ML_BODY
    sta ML_ZP+1
    jsr ml_zlen_body
    sta ml_b64_in
    inc ml_b64_in
    lda #0
    sta ml_b64_i
    sta ml_b64_o
ml_b64_enc_loop:
    lda ml_b64_i
    cmp ml_b64_in
    bcs ml_b64_enc_done
    lda #0
    sta ml_b64_have
    jsr ml_b64_take
    sta ml_b64_a
    jsr ml_b64_take
    sta ml_b64_b
    jsr ml_b64_take
    sta ml_b64_c
    lda ml_b64_a
    lsr
    lsr
    jsr ml_b64_emit
    lda ml_b64_a
    and #3
    asl
    asl
    asl
    asl
    sta ml_tmp_a
    lda ml_b64_b
    lsr
    lsr
    lsr
    lsr
    ora ml_tmp_a
    jsr ml_b64_emit
    lda ml_b64_have
    cmp #1
    beq ml_b64_pad2
    lda ml_b64_b
    and #$0f
    asl
    asl
    sta ml_tmp_a
    lda ml_b64_c
    lsr
    lsr
    lsr
    lsr
    lsr
    lsr
    ora ml_tmp_a
    jsr ml_b64_emit
    lda ml_b64_have
    cmp #2
    beq ml_b64_pad1
    lda ml_b64_c
    and #$3f
    jsr ml_b64_emit
    jmp ml_b64_enc_loop
ml_b64_pad2:
    lda #'='
    jsr ml_b64_emit_raw
    lda #'='
    jsr ml_b64_emit_raw
    jmp ml_b64_enc_done
ml_b64_pad1:
    lda #'='
    jsr ml_b64_emit_raw
ml_b64_enc_done:
    ldx ml_b64_o
    lda #0
    sta ML_DEC,x
    rts

ml_b64_take:
    lda ml_b64_i
    cmp ml_b64_in
    bcs ml_b64_take_zero
    tay
    lda (ML_ZP),y
    inc ml_b64_i
    inc ml_b64_have
    rts
ml_b64_take_zero:
    lda #0
    rts

ml_b64_emit:
    tax
    lda ml_b64_chars,x
ml_b64_emit_raw:
    ldx ml_b64_o
    sta ML_DEC,x
    inc ml_b64_o
    rts

ml_b64_decode_users:
    lda #0
    sta ml_b64_i
    sta ml_dec_len
    lda #2
    sta ml_dec_len
    lda #' '
    sta ML_DEC+1
ml_b64_dec_loop:
    jsr ml_b64_dec_val
    bcs ml_b64_dec_done
    sta ml_b64_a
    jsr ml_b64_dec_val
    bcs ml_b64_dec_done
    sta ml_b64_b
    lda ml_b64_a
    asl
    asl
    sta ml_tmp_a
    lda ml_b64_b
    lsr
    lsr
    lsr
    lsr
    ora ml_tmp_a
    jsr ml_dec_store
    jsr ml_b64_dec_val
    bcs ml_b64_dec_done
    sta ml_b64_c
    lda ml_b64_b
    and #$0f
    asl
    asl
    asl
    asl
    sta ml_tmp_a
    lda ml_b64_c
    lsr
    lsr
    ora ml_tmp_a
    jsr ml_dec_store
    jsr ml_b64_dec_val
    bcs ml_b64_dec_done
    sta ml_b64_a
    lda ml_b64_c
    and #3
    asl
    asl
    asl
    asl
    asl
    asl
    sta ml_tmp_a
    lda ml_b64_a
    ora ml_tmp_a
    jsr ml_dec_store
    jmp ml_b64_dec_loop
ml_b64_dec_done:
    rts

ml_dec_store:
    ldx ml_dec_len
    sta ML_DEC,x
    inc ml_dec_len
    rts

ml_b64_dec_val:
    ldx ml_b64_i
    lda ML_USERS,x
    beq ml_b64_dec_end
    cmp #'='
    beq ml_b64_dec_end
    inc ml_b64_i
    jsr ml_b64_index
    bcc ml_b64_dec_val
    clc
    rts
ml_b64_dec_end:
    sec
    rts

ml_b64_index:
    ldx #0
ml_b64_index_loop:
    cmp ml_b64_chars,x
    beq ml_b64_index_hit
    inx
    cpx #64
    bne ml_b64_index_loop
    clc
    rts
ml_b64_index_hit:
    txa
    sec
    rts

ml_zlen_body:
    ldy #0
ml_zlen_body_loop:
    lda ML_BODY,y
    beq ml_zlen_body_done
    iny
    bne ml_zlen_body_loop
ml_zlen_body_done:
    tya
    rts

// ---------------------------------------------------------------------------
// Config and strings
// ---------------------------------------------------------------------------
ml_defaults:
    lda #<ml_mac
    sta ml_dest
    lda #>ml_mac
    sta ml_dest+1
    lda #<ml_def_mac
    ldy #>ml_def_mac
    jsr ml_copy_const
    lda #<ml_regid
    sta ml_dest
    lda #>ml_regid
    sta ml_dest+1
    lda #<ml_def_reg
    ldy #>ml_def_reg
    jsr ml_copy_const
    lda #<ml_nick
    sta ml_dest
    lda #>ml_nick
    sta ml_dest+1
    lda #<ml_def_nick
    ldy #>ml_def_nick
    jsr ml_copy_const
    lda #<ml_server
    sta ml_dest
    lda #>ml_server
    sta ml_dest+1
    lda #<ml_def_server
    ldy #>ml_def_server
    jsr ml_copy_const
    lda #<ml_configured
    sta ml_dest
    lda #>ml_configured
    sta ml_dest+1
    lda #<ml_def_conf
    ldy #>ml_def_conf
    jsr ml_copy_const
    lda #<ml_time
    sta ml_dest
    lda #>ml_time
    sta ml_dest+1
    lda #<ml_def_time
    ldy #>ml_def_time
    jsr ml_copy_const
    lda #'0'
    sta ml_lastpub
    lda #0
    sta ml_lastpub+1
    sta ml_lastpriv+1
    sta ml_lastsys+1
    lda #'0'
    sta ml_lastpriv
    sta ml_lastsys
    rts

ml_copy_const:
    // A/Y source, dest in ml_dest
    sta ML_ZP
    sty ML_ZP+1
    lda ml_dest
    sta ML_ZP2
    lda ml_dest+1
    sta ML_ZP2+1
    ldy #0
ml_copy_const_loop:
    lda (ML_ZP),y
    sta (ML_ZP2),y
    beq ml_copy_const_done
    iny
    bne ml_copy_const_loop
ml_copy_const_done:
    rts

ml_load_cfg:
    lda #15
    ldx ml_device
    ldy #15
    jsr $ffba
    lda #0
    jsr $ffbd
    jsr $ffc0
    lda #15
    jsr $ffc3
    lda #3
    ldx ml_device
    ldy #3
    jsr $ffba
    lda #ml_cfgname_len
    ldx #<ml_cfgname_r
    ldy #>ml_cfgname_r
    jsr $ffbd
    jsr $ffc0
    bcs ml_load_cfg_done
    ldx #3
    jsr $ffc6
    ldy #0
ml_load_cfg_loop:
    jsr $ffcf
    sta ML_CFG,y
    iny
    jsr $ffb7
    bne ml_load_cfg_end
    cpy #0
    bne ml_load_cfg_loop
ml_load_cfg_end:
    jsr $ffcc
    lda #3
    jsr $ffc3
    jsr ml_unpack_cfg
ml_load_cfg_done:
    rts

ml_save_cfg:
    jsr ml_pack_cfg
    lda #15
    ldx ml_device
    ldy #15
    jsr $ffba
    lda #ml_scratch_len
    ldx #<ml_scratch
    ldy #>ml_scratch
    jsr $ffbd
    jsr $ffc0
    lda #15
    jsr $ffc3
    lda #3
    ldx ml_device
    ldy #3
    jsr $ffba
    lda #ml_cfgname_w_len
    ldx #<ml_cfgname_w
    ldy #>ml_cfgname_w
    jsr $ffbd
    jsr $ffc0
    bcs ml_save_cfg_done
    ldx #3
    jsr $ffc9
    ldy #0
ml_save_cfg_loop:
    lda ML_CFG,y
    beq ml_save_cfg_end
    jsr $ffd2
    iny
    bne ml_save_cfg_loop
ml_save_cfg_end:
    jsr $ffcc
    lda #3
    jsr $ffc3
ml_save_cfg_done:
    rts

ml_pack_cfg:
    // mac|regid|nick|server|configured|time|lastpub|lastpriv|lastsys
    ldy #0
    ldx #0
    jsr ml_pack_one_mac
    rts

ml_pack_one_mac:
    ldx #0
ml_pack_mac:
    lda ml_mac,x
    beq ml_pack_mac_sep
    sta ML_CFG,y
    inx
    iny
    bne ml_pack_mac
ml_pack_mac_sep:
    lda #'|'
    sta ML_CFG,y
    iny
    ldx #0
ml_pack_reg:
    lda ml_regid,x
    beq ml_pack_reg_sep
    sta ML_CFG,y
    inx
    iny
    bne ml_pack_reg
ml_pack_reg_sep:
    lda #'|'
    sta ML_CFG,y
    iny
    ldx #0
ml_pack_nick:
    lda ml_nick,x
    beq ml_pack_nick_sep
    sta ML_CFG,y
    inx
    iny
    bne ml_pack_nick
ml_pack_nick_sep:
    lda #'|'
    sta ML_CFG,y
    iny
    ldx #0
ml_pack_server:
    lda ml_server,x
    beq ml_pack_server_sep
    sta ML_CFG,y
    inx
    iny
    bne ml_pack_server
ml_pack_server_sep:
    lda #'|'
    sta ML_CFG,y
    iny
    ldx #0
ml_pack_conf:
    lda ml_configured,x
    beq ml_pack_conf_sep
    sta ML_CFG,y
    inx
    iny
    bne ml_pack_conf
ml_pack_conf_sep:
    lda #'|'
    sta ML_CFG,y
    iny
    ldx #0
ml_pack_time:
    lda ml_time,x
    beq ml_pack_time_sep
    sta ML_CFG,y
    inx
    iny
    bne ml_pack_time
ml_pack_time_sep:
    lda #'|'
    sta ML_CFG,y
    iny
    ldx #0
ml_pack_pub:
    lda ml_lastpub,x
    beq ml_pack_pub_sep
    sta ML_CFG,y
    inx
    iny
    bne ml_pack_pub
ml_pack_pub_sep:
    lda #'|'
    sta ML_CFG,y
    iny
    ldx #0
ml_pack_priv:
    lda ml_lastpriv,x
    beq ml_pack_priv_sep
    sta ML_CFG,y
    inx
    iny
    bne ml_pack_priv
ml_pack_priv_sep:
    lda #'|'
    sta ML_CFG,y
    iny
    ldx #0
ml_pack_sys:
    lda ml_lastsys,x
    beq ml_pack_done
    sta ML_CFG,y
    inx
    iny
    bne ml_pack_sys
ml_pack_done:
    lda #0
    sta ML_CFG,y
    rts

ml_unpack_cfg:
    // only accept if first field looks present
    lda ML_CFG
    beq ml_unpack_rts
    ldx #0
    ldy #0
    jsr ml_unpack_field_mac
ml_unpack_rts:
    rts

ml_unpack_field_mac:
    ldx #0
ml_unpack_mac:
    lda ML_CFG,y
    bne *+5
    jmp ml_unpack_done
    cmp #'|'
    beq ml_unpack_mac_done
    sta ml_mac,x
    iny
    inx
    bne ml_unpack_mac
ml_unpack_mac_done:
    lda #0
    sta ml_mac,x
    iny
    ldx #0
ml_unpack_reg:
    lda ML_CFG,y
    bne *+5
    jmp ml_unpack_done
    cmp #'|'
    beq ml_unpack_reg_done
    sta ml_regid,x
    iny
    inx
    bne ml_unpack_reg
ml_unpack_reg_done:
    lda #0
    sta ml_regid,x
    iny
    ldx #0
ml_unpack_nick:
    lda ML_CFG,y
    bne *+5
    jmp ml_unpack_done
    cmp #'|'
    beq ml_unpack_nick_done
    sta ml_nick,x
    iny
    inx
    bne ml_unpack_nick
ml_unpack_nick_done:
    lda #0
    sta ml_nick,x
    iny
    ldx #0
ml_unpack_server:
    lda ML_CFG,y
    bne *+5
    jmp ml_unpack_done
    cmp #'|'
    beq ml_unpack_server_done
    sta ml_server,x
    iny
    inx
    bne ml_unpack_server
ml_unpack_server_done:
    lda #0
    sta ml_server,x
    iny
    ldx #0
ml_unpack_conf:
    lda ML_CFG,y
    bne *+5
    jmp ml_unpack_done
    cmp #'|'
    beq ml_unpack_conf_done
    sta ml_configured,x
    iny
    inx
    bne ml_unpack_conf
ml_unpack_conf_done:
    lda #0
    sta ml_configured,x
    iny
    ldx #0
ml_unpack_time:
    lda ML_CFG,y
    bne *+5
    jmp ml_unpack_done
    cmp #'|'
    beq ml_unpack_time_done
    sta ml_time,x
    iny
    inx
    bne ml_unpack_time
ml_unpack_time_done:
    lda #0
    sta ml_time,x
    iny
    ldx #0
ml_unpack_pub:
    lda ML_CFG,y
    bne *+5
    jmp ml_unpack_done
    cmp #'|'
    beq ml_unpack_pub_done
    sta ml_lastpub,x
    iny
    inx
    bne ml_unpack_pub
ml_unpack_pub_done:
    lda #0
    sta ml_lastpub,x
    iny
    ldx #0
ml_unpack_priv:
    lda ML_CFG,y
    bne *+5
    jmp ml_unpack_done
    cmp #'|'
    beq ml_unpack_priv_done
    sta ml_lastpriv,x
    iny
    inx
    bne ml_unpack_priv
ml_unpack_priv_done:
    lda #0
    sta ml_lastpriv,x
    iny
    ldx #0
ml_unpack_sys:
    lda ML_CFG,y
    beq ml_unpack_sys_done
    cmp #'|'
    beq ml_unpack_sys_done
    sta ml_lastsys,x
    iny
    inx
    bne ml_unpack_sys
ml_unpack_sys_done:
    lda #0
    sta ml_lastsys,x
ml_unpack_done:
    rts

// WIFI:MAC on device 30 returns "0,aa:bb:cc:dd:ee:ff".
// Chat64 drops the first two MAC bytes and appends a CRC byte:
// the two's complement of the sum of the remaining four bytes.
// The eight MAC digits are lowercase; the CRC digits are uppercase,
// matching Arduino String(..., HEX).
ml_read_mac:
    lda #15
    ldx #30
    ldy #15
    jsr $ffba
    lda #0
    jsr $ffbd
    jsr $ffc0
    bcs ml_read_mac_fail
    jsr $ffb7
    and #$80
    bne ml_read_mac_fail
    ldx #15
    jsr $ffc9
    ldy #0
ml_read_mac_cmd:
    lda ml_wifi_mac,y
    beq ml_read_mac_cmd_done
    jsr ml_ascii_petscii
    jsr $ffd2
    iny
    bne ml_read_mac_cmd
ml_read_mac_cmd_done:
    // UNLISTEN ends the command. A trailing CR stays on the payload, and
    // device 30 then treats "WIFI:MAC" as an unknown WIFI word.
    jsr $ffcc
    ldx #15
    jsr $ffc6
    ldy #0
ml_read_mac_loop:
    jsr $ffcf
    cmp #13
    beq ml_read_mac_got
    sta ml_mac_reply,y
    iny
    cpy #31
    beq ml_read_mac_got
    jsr $ffb7
    beq ml_read_mac_loop
ml_read_mac_got:
    lda #0
    sta ml_mac_reply,y
    jsr $ffcc
    lda #15
    jsr $ffc3
    jmp ml_parse_mac
ml_read_mac_fail:
    lda #15
    jsr $ffc3
    jsr $ffcc
    rts

ml_parse_mac:
    lda ml_mac_reply
    cmp #'0'
    beq ml_parse_mac_comma
    jmp ml_parse_mac_rts
ml_parse_mac_comma:
    lda ml_mac_reply+1
    cmp #','
    beq ml_parse_mac_start
    jmp ml_parse_mac_rts
ml_parse_mac_start:
    ldx #0
    ldy #2
ml_parse_mac_hex:
    lda ml_mac_reply,y
    beq ml_parse_mac_check
    cmp #':'
    beq ml_parse_mac_next
    jsr ml_hex_value
    bcs ml_parse_mac_digit
    jmp ml_parse_mac_rts
ml_parse_mac_digit:
    sta ml_mac_digits,x
    inx
    cpx #12
    beq ml_parse_mac_check
ml_parse_mac_next:
    iny
    bne ml_parse_mac_hex
ml_parse_mac_check:
    cpx #12
    beq ml_parse_mac_ok
    jmp ml_parse_mac_rts
ml_parse_mac_ok:
    // drop the first two bytes, four hex digits
    ldx #0
    lda #0
    sta ml_mac_sum
ml_parse_mac_byte:
    lda ml_mac_digits+4,x
    jsr ml_hex_nibble
    asl
    asl
    asl
    asl
    sta ml_mac_hi
    lda ml_mac_digits+5,x
    jsr ml_hex_nibble
    ora ml_mac_hi
    sta ml_mac_hi
    clc
    adc ml_mac_sum
    sta ml_mac_sum
    // store lowercase hex of this byte into the id
    txa
    pha
    lda ml_mac_hi
    jsr ml_hex_lower
    pla
    tax
    inx
    inx
    cpx #8
    bne ml_parse_mac_byte
    lda ml_mac_sum
    eor #$ff
    clc
    adc #1
    sta ml_mac_hi
    lsr
    lsr
    lsr
    lsr
    jsr ml_hex_upper_digit
    sta ml_mac+8
    lda ml_mac_hi
    and #$0f
    jsr ml_hex_upper_digit
    sta ml_mac+9
    lda #0
    sta ml_mac+10
ml_parse_mac_rts:
    rts

ml_hex_value:
    cmp #'0'
    bcc ml_hex_value_no
    cmp #'9'+1
    bcc ml_hex_value_digit
    cmp #'A'
    bcc ml_hex_value_lower
    cmp #'F'+1
    bcc ml_hex_value_upper
ml_hex_value_lower:
    cmp #'a'
    bcc ml_hex_value_shift
    cmp #'f'+1
    bcs ml_hex_value_shift
    sec
    sbc #'a'-10
    sec
    rts
ml_hex_value_upper:
    // $41-$46 is also unshifted PETSCII a-f from WIFI:MAC
    sec
    sbc #'A'-10
    sec
    rts
ml_hex_value_shift:
    cmp #$c1
    bcc ml_hex_value_no
    cmp #$c7
    bcs ml_hex_value_no
    sec
    sbc #$c1-10
    sec
    rts
ml_hex_value_digit:
    sec
    sbc #'0'
    sec
    rts
ml_hex_value_no:
    clc
    rts

ml_hex_nibble:
    // A is already a hex value 0-15 stored by ml_hex_value
    rts

ml_hex_lower:
    pha
    lsr
    lsr
    lsr
    lsr
    jsr ml_hex_lower_digit
    sta ml_mac,x
    pla
    and #$0f
    jsr ml_hex_lower_digit
    sta ml_mac+1,x
    rts

ml_hex_lower_digit:
    cmp #10
    bcc ml_hex_lower_num
    clc
    adc #'a'-10
    rts
ml_hex_lower_num:
    clc
    adc #'0'
    rts

ml_hex_upper_digit:
    cmp #10
    bcc ml_hex_upper_num
    clc
    adc #'A'-10
    rts
ml_hex_upper_num:
    clc
    adc #'0'
    rts

// Device 30 command channel. A/Y is an ASCII command. The PETSCII reply
// is stored in ml_wifi_reply and converted back to ASCII. Carry set on failure.
ml_dev30_cmd:
    sta ML_ZP
    sty ML_ZP+1
    lda #15
    ldx #30
    ldy #15
    jsr $ffba
    lda #0
    jsr $ffbd
    jsr $ffc0
    bcs ml_dev30_fail
    jsr $ffb7
    and #$80
    bne ml_dev30_fail
    ldx #15
    jsr $ffc9
    ldy #0
ml_dev30_write:
    lda (ML_ZP),y
    beq ml_dev30_wrote
    jsr ml_ascii_petscii
    jsr $ffd2
    iny
    bne ml_dev30_write
ml_dev30_wrote:
    // UNLISTEN ends the command. Device 30 matches WIFI only when the
    // payload is exactly "WIFI" or "WIFI:...", so a trailing CR makes the
    // status query fall through to DOS and the menu stays locked.
    jsr $ffcc
    ldx #15
    jsr $ffc6
    ldy #0
ml_dev30_read:
    jsr $ffcf
    cmp #13
    beq ml_dev30_got
    jsr ml_petscii_ascii
    sta ml_wifi_reply,y
    iny
    cpy #95
    beq ml_dev30_got
    jsr $ffb7
    beq ml_dev30_read
ml_dev30_got:
    lda #0
    sta ml_wifi_reply,y
    jsr $ffcc
    lda #15
    jsr $ffc3
    clc
    rts
ml_dev30_fail:
    lda #0
    sta ml_wifi_reply
    lda #15
    jsr $ffc3
    jsr $ffcc
    sec
    rts

ml_petscii_ascii:
    cmp #$41
    bcc ml_petscii_ascii_rts
    cmp #$5b
    bcs ml_petscii_ascii_shift
    clc
    adc #$20
    rts
ml_petscii_ascii_shift:
    cmp #$c1
    bcc ml_petscii_ascii_rts
    cmp #$db
    bcs ml_petscii_ascii_rts
    sec
    sbc #$80
ml_petscii_ascii_rts:
    rts

// X? on device 30 answers 09,<PRODUCT_ID firmware>,00,00.
// The text between the first two commas is Meatloaf's version string.
// A failed read leaves the version already stored, so a later command
// cannot wipe a string that boot already read.
ml_read_version:
    lda #<ml_xquery
    ldy #>ml_xquery
    jsr ml_dev30_cmd
    bcs ml_read_version_rts
    lda ml_wifi_reply
    cmp #'0'
    bne ml_read_version_rts
    lda ml_wifi_reply+1
    cmp #'9'
    bne ml_read_version_rts
    lda ml_wifi_reply+2
    cmp #','
    bne ml_read_version_rts
    ldx #3
    ldy #0
ml_read_version_copy:
    lda ml_wifi_reply,x
    beq ml_read_version_done
    cmp #','
    beq ml_read_version_done
    sta ml_version,y
    inx
    iny
    cpy #31
    bne ml_read_version_copy
ml_read_version_done:
    lda #0
    sta ml_version,y
ml_read_version_rts:
    rts

ml_wifi_query:
    lda #0
    sta ml_wifi_up
    sta ml_wifi_ssid
    sta ml_wifi_ip
    lda #<ml_wifi_status
    ldy #>ml_wifi_status
    jsr ml_dev30_cmd
    bcs ml_wifi_query_fail
    lda ml_wifi_reply
    cmp #'0'
    bne ml_wifi_query_fail
    lda ml_wifi_reply+1
    cmp #','
    beq ml_wifi_query_fields
ml_wifi_query_fail:
    jmp ml_wifi_query_rts
ml_wifi_query_fields:
    // state, then ssid, ip, rssi. The ssid may contain commas, so the
    // ip and rssi are taken from the end.
    ldx #2
    ldy #0
ml_wifi_state:
    lda ml_wifi_reply,x
    bne ml_wifi_state_char
    jmp ml_wifi_query_rts
ml_wifi_state_char:
    cmp #','
    beq ml_wifi_state_done
    sta ml_wifi_statebuf,y
    inx
    iny
    cpy #15
    bne ml_wifi_state
ml_wifi_state_done:
    lda #0
    sta ml_wifi_statebuf,y
    inx
    stx ml_wifi_ssid_at
    jsr ml_wifi_last_comma
    bcc ml_wifi_query_have_comma
    jmp ml_wifi_query_rts
ml_wifi_query_have_comma:
    // Y is the index of the comma before rssi. Walk back to the comma before ip.
    dey
ml_wifi_ip_comma:
    cpy ml_wifi_ssid_at
    bcs ml_wifi_ip_comma_ok
    jmp ml_wifi_query_rts
ml_wifi_ip_comma_ok:
    lda ml_wifi_reply,y
    cmp #','
    beq ml_wifi_ip_found
    dey
    bne ml_wifi_ip_comma
    jmp ml_wifi_query_rts
ml_wifi_ip_found:
    sty ml_wifi_ip_comma_at
    iny
    ldx #0
ml_wifi_copy_ip:
    lda ml_wifi_reply,y
    beq ml_wifi_copy_ip_done
    cmp #','
    beq ml_wifi_copy_ip_done
    sta ml_wifi_ip,x
    iny
    inx
    cpx #15
    bne ml_wifi_copy_ip
ml_wifi_copy_ip_done:
    lda #0
    sta ml_wifi_ip,x
    ldx ml_wifi_ssid_at
    ldy #0
ml_wifi_copy_ssid:
    cpx ml_wifi_ip_comma_at
    beq ml_wifi_copy_ssid_done
    lda ml_wifi_reply,x
    sta ml_wifi_ssid,y
    inx
    iny
    cpy #32
    bne ml_wifi_copy_ssid
ml_wifi_copy_ssid_done:
    lda #0
    sta ml_wifi_ssid,y
    lda #<ml_wifi_statebuf
    ldy #>ml_wifi_statebuf
    jsr ml_wifi_is_connected
    bcc ml_wifi_query_rts
    lda #1
    sta ml_wifi_up
    rts
ml_wifi_query_rts:
    rts

// Official WiFi save sends status 2 when the cartridge is not already
// fully configured. The C64 sends that status as screen code 2, and this
// backend stores the matching ASCII byte. Status 3 and 4 stay as they are.
ml_wifi_mark:
    lda ml_wifi_up
    beq ml_wifi_mark_rts
    lda ml_configured
    cmp #2
    beq ml_wifi_mark_rts
    cmp #3
    beq ml_wifi_mark_rts
    cmp #4
    beq ml_wifi_mark_rts
    cmp #'b'
    beq ml_wifi_mark_rts
    cmp #'c'
    beq ml_wifi_mark_rts
    cmp #'d'
    beq ml_wifi_mark_rts
    lda #'b'
    sta ml_configured
    lda #0
    sta ml_configured+1
    jsr ml_save_cfg
ml_wifi_mark_rts:
    rts

ml_wifi_last_comma:
    ldy #0
ml_wifi_last_scan:
    lda ml_wifi_reply,y
    beq ml_wifi_last_done
    iny
    bne ml_wifi_last_scan
ml_wifi_last_done:
    dey
ml_wifi_last_back:
    cpy #2
    bcc ml_wifi_last_fail
    lda ml_wifi_reply,y
    cmp #','
    beq ml_wifi_last_ok
    dey
    bne ml_wifi_last_back
ml_wifi_last_fail:
    sec
    rts
ml_wifi_last_ok:
    clc
    rts

ml_wifi_is_connected:
    sta ML_ZP
    sty ML_ZP+1
    ldy #0
ml_wifi_is_connected_loop:
    lda ml_txt_wifi_connected,y
    beq ml_wifi_is_connected_end
    cmp (ML_ZP),y
    bne ml_wifi_is_connected_no
    iny
    bne ml_wifi_is_connected_loop
ml_wifi_is_connected_end:
    lda (ML_ZP),y
    bne ml_wifi_is_connected_no
    sec
    rts
ml_wifi_is_connected_no:
    clc
    rts

ml_same_zero_ip:
    sta ML_ZP
    sty ML_ZP+1
    ldy #0
ml_same_zero_loop:
    lda ml_txt_zero_ip,y
    cmp (ML_ZP),y
    bne ml_same_zero_no
    lda ml_txt_zero_ip,y
    beq ml_same_zero_yes
    iny
    bne ml_same_zero_loop
ml_same_zero_yes:
    sec
    rts
ml_same_zero_no:
    clc
    rts

ml_trim_z:
    ldy #0
ml_trim_z_len:
    lda (ML_ZP),y
    beq ml_trim_z_back
    iny
    bne ml_trim_z_len
ml_trim_z_back:
    dey
    bmi ml_trim_z_rts
    lda (ML_ZP),y
    cmp #32
    bne ml_trim_z_rts
    lda #0
    sta (ML_ZP),y
    jmp ml_trim_z_back
ml_trim_z_rts:
    rts

ml_wifi_build_connect:
    ldx #0
    ldy #0
ml_wifi_build_prefix:
    lda ml_wifi_connect,y
    beq ml_wifi_build_ssid
    sta ml_wifi_cmd,x
    inx
    iny
    bne ml_wifi_build_prefix
ml_wifi_build_ssid:
    lda ml_field0
    sta ML_ZP
    lda ml_field0+1
    sta ML_ZP+1
    jsr ml_wifi_append
    lda ml_field1
    sta ML_ZP
    lda ml_field1+1
    sta ML_ZP+1
    ldy #0
    lda (ML_ZP),y
    beq ml_wifi_build_done
    lda #','
    sta ml_wifi_cmd,x
    inx
    jsr ml_wifi_append
ml_wifi_build_done:
    lda #0
    sta ml_wifi_cmd,x
    rts

ml_wifi_append:
    ldy #0
ml_wifi_append_loop:
    cpx #120
    bcs ml_wifi_append_rts
    lda (ML_ZP),y
    beq ml_wifi_append_rts
    cmp #','
    beq ml_wifi_append_comma
    cmp #'%'
    beq ml_wifi_append_pct
    sta ml_wifi_cmd,x
    inx
    iny
    bne ml_wifi_append_loop
ml_wifi_append_comma:
    lda #'%'
    sta ml_wifi_cmd,x
    inx
    lda #'2'
    sta ml_wifi_cmd,x
    inx
    lda #'C'
    sta ml_wifi_cmd,x
    inx
    iny
    bne ml_wifi_append_loop
ml_wifi_append_pct:
    lda #'%'
    sta ml_wifi_cmd,x
    inx
    lda #'2'
    sta ml_wifi_cmd,x
    inx
    lda #'5'
    sta ml_wifi_cmd,x
    inx
    iny
    bne ml_wifi_append_loop
ml_wifi_append_rts:
    rts

ml_in_to_ascii:
    ldx #0
ml_in_to_ascii_loop:
    lda ML_IN,x
    cmp #128
    beq ml_in_to_ascii_done
    jsr ml_screen_ascii
    sta ML_IN,x
    inx
    bne ml_in_to_ascii_loop
ml_in_to_ascii_done:
    lda #0
    sta ML_IN,x
    rts

ml_trim_in:
    ldx #0
ml_trim_in_loop:
    lda ML_IN,x
    beq ml_trim_in_rts
    inx
    bne ml_trim_in_loop
ml_trim_in_rts:
    dex
    bmi ml_trim_in_done
    lda ML_IN,x
    cmp #32
    bne ml_trim_in_done
    lda #0
    sta ML_IN,x
    jmp ml_trim_in_rts
ml_trim_in_done:
    rts

ml_copy_ascii_in:
    sta ML_ZP2
    sty ML_ZP2+1
    ldy #0
ml_copy_ascii_in_loop:
    lda ML_IN,y
    sta (ML_ZP2),y
    beq ml_copy_ascii_in_done
    iny
    bne ml_copy_ascii_in_loop
ml_copy_ascii_in_done:
    rts

ml_split_in:
    jsr ml_in_to_ascii
    // fields separated by 129
    lda #<ML_IN
    sta ml_field0
    lda #>ML_IN
    sta ml_field0+1
    ldx #0
ml_split_find1:
    lda ML_IN,x
    beq ml_split_done
    cmp #129
    beq ml_split_got1
    inx
    bne ml_split_find1
ml_split_got1:
    lda #0
    sta ML_IN,x
    inx
    txa
    clc
    adc #<ML_IN
    sta ml_field1
    lda #>ML_IN
    adc #0
    sta ml_field1+1
ml_split_find2:
    lda ML_IN,x
    beq ml_split_done
    cmp #129
    beq ml_split_got2
    inx
    bne ml_split_find2
ml_split_got2:
    lda #0
    sta ML_IN,x
    inx
    txa
    clc
    adc #<ML_IN
    sta ml_field2
    lda #>ML_IN
    adc #0
    sta ml_field2+1
ml_split_done:
    rts

ml_copy_z:
    // copy zero-terminated ML_ZP to A/Y dest
    sta ML_ZP2
    sty ML_ZP2+1
    ldy #0
ml_copy_z_loop:
    lda (ML_ZP),y
    sta (ML_ZP2),y
    beq ml_copy_z_done
    iny
    bne ml_copy_z_loop
ml_copy_z_done:
    rts

ml_copy_field0:
    sta ML_ZP2
    sty ML_ZP2+1
    lda ml_field0
    sta ML_ZP
    lda ml_field0+1
    sta ML_ZP+1
    jmp ml_copy_z

ml_zlen:
    ldy #0
ml_zlen_loop:
    lda (ML_ZP),y
    beq ml_zlen_done
    iny
    bne ml_zlen_loop
ml_zlen_done:
    tya
    rts

ml_nick_spaces:
    ldx #0
ml_nick_spaces_loop:
    lda ml_nick,x
    beq ml_nick_spaces_done
    cmp #32
    bne ml_nick_spaces_next
    lda #'_'
    sta ml_nick,x
ml_nick_spaces_next:
    inx
    bne ml_nick_spaces_loop
ml_nick_spaces_done:
    rts

ml_http_trim:
    ldx #0
ml_http_trim_loop:
    lda ML_HTTP,x
    beq ml_http_trim_rts
    inx
    bne ml_http_trim_loop
ml_http_trim_rts:
    dex
    bmi ml_http_trim_done
    lda ML_HTTP,x
    cmp #32
    beq ml_http_trim_cut
    cmp #13
    beq ml_http_trim_cut
    cmp #10
    bne ml_http_trim_done
ml_http_trim_cut:
    lda #0
    sta ML_HTTP,x
    jmp ml_http_trim_rts
ml_http_trim_done:
    rts

ml_http_equals:
    sta ML_ZP
    sty ML_ZP+1
    ldy #0
ml_http_equals_loop:
    lda (ML_ZP),y
    cmp ML_HTTP,y
    bne ml_http_equals_no
    lda (ML_ZP),y
    beq ml_http_equals_yes
    iny
    bne ml_http_equals_loop
ml_http_equals_yes:
    clc
    rts
ml_http_equals_no:
    sec
    rts

// ---------------------------------------------------------------------------
// Data
// ---------------------------------------------------------------------------
ml_save_a:        .byte 0
ml_save_x:        .byte 0
ml_save_y:        .byte 0
ml_booted:        .byte 0
ml_present:       .byte 0
ml_device:        .byte 8
ml_collect:       .byte 0
ml_expect:        .byte 0
ml_got:           .byte 0
ml_cmd:           .byte 0
ml_in_len:        .byte 0
ml_rx_len:        .byte 0
ml_send_error:    .byte 0
ml_msgtype:       .byte 0
ml_have_msg:      .byte 0
ml_http_ok:       .byte 0
ml_http_len:      .byte 0,0
ml_msg_start:     .byte 0
ml_body_len:      .byte 0
ml_body_first:    .byte 0
ml_form_len:      .byte 0,0
ml_body_ptr:      .word 0
ml_dest:          .word 0
ml_key_walk:      .word 0
ml_tmp_y:         .byte 0
ml_save_y2:       .byte 0
ml_userpage:      .byte 0
ml_pmcount:       .byte 0
ml_lines:         .byte 1
ml_dec_len:       .byte 0
ml_admin_got:     .byte 0
ml_urgent:        .byte 0
ml_urgent_color:  .byte 146
ml_conn_color:    .byte 146
ml_regstatus:     .byte 'x'
ml_name_len:      .byte 0
ml_tmp_a:         .byte 0
ml_tmp_x:         .byte 0
ml_dec_started:   .byte 0
ml_b64_in:        .byte 0
ml_b64_i:         .byte 0
ml_b64_o:         .byte 0
ml_b64_a:         .byte 0
ml_b64_b:         .byte 0
ml_b64_c:         .byte 0
ml_b64_have:      .byte 0
ml_field0:        .word 0
ml_field1:        .word 0
ml_field2:        .word 0
ml_key_ptr:       .word 0
ml_urgent_ptr:    .word 0
ml_page_digit:    .byte 0,0
ml_status:        .byte 0,0,0,0
ml_rowid:         .fill 12,0
ml_recip:         .fill 16,0
ml_urgent_text:   .fill 48,0
ml_conn_text:     .fill 40,0
ml_admin:         .fill 80,0
ml_url:           .fill 80,0
ml_name:          .fill 80,0

ml_mac:           .fill 16,0
ml_mac_reply:     .fill 32,0
ml_mac_digits:    .fill 12,0
ml_mac_sum:       .byte 0
ml_mac_hi:        .byte 0
ml_wifi_mac:      .text "WIFI:MAC"
                  .byte 0
ml_wifi_status:   .text "WIFI"
                  .byte 0
ml_xquery:        .text "x?"
                  .byte 0
ml_version:       .fill 32,0
ml_wifi_enable:   .text "WIFI:ENABLE"
                  .byte 0
ml_wifi_connect:  .text "WIFI:CONNECT,"
                  .byte 0
ml_wifi_reply:    .fill 96,0
ml_wifi_cmd:      .fill 128,0
ml_wifi_ssid:     .fill 33,0
ml_wifi_ip:       .fill 16,0
ml_wifi_statebuf: .fill 16,0
ml_wifi_up:       .byte 0
ml_wifi_ssid_at:  .byte 0
ml_wifi_ip_comma_at: .byte 0
ml_txt_wifi_connected: .text "connected"
                  .byte 0
ml_txt_zero_ip:   .text "0.0.0.0"
                  .byte 0
ml_txt_wifi_ip:   .text "Connected with ip "
                  .byte 0
ml_txt_wifi_down: .text "Not Connected to Wifi"
                  .byte 0
ml_regid:         .fill 20,0
ml_nick:          .fill 16,0
ml_server:        .fill 40,0
ml_configured:    .fill 8,0
ml_time:          .fill 8,0
ml_lastpub:       .fill 12,0
ml_lastpriv:      .fill 12,0
ml_lastsys:       .fill 12,0

ml_txt_wifi:      .text "Connected with WiFi!"
                  .byte 0
ml_txt_meatloaf:  .text "meatloaf"
                  .byte 0
ml_txt_sw:        .text "3.84"
                  .byte 0
ml_txt_rom:       .text "3.79"
                  .byte 0
ml_txt_nopm:      .text "~~~~~~~~~~~~"
                  .byte 0
ml_txt_pm:        .text "[pm:"
                  .byte 0
ml_txt_pm2:       .text " (F5)]"
                  .byte 0
ml_txt_unknown:   .text "System:  Unknown user"
                  .byte 0
ml_txt_sendfail:  .text "System:     ERROR sending the message"
                  .byte 0
ml_txt_connected: .text "Connected"
                  .byte 0
ml_txt_notconn:   .text "Not connected"
                  .byte 0
ml_txt_connok:    .text "Connected to chat server!"
                  .byte 0
ml_txt_connfail:  .text "Server found but failed to connect"
                  .byte 0
ml_txt_noserver:  .text "No chatserver here!"
                  .byte 0
ml_txt_connerr:   .text "Error, check server name!"
                  .byte 0
ml_txt_http:      .text "http://"
                  .byte 0
ml_txt_mpost:     .text "m post"
                  .byte 0
ml_txt_ctype:     .text "h content-type: application/x-www-form-urlencoded"
                  .byte 0
ml_txt_s:         .text "s"
                  .byte 0
ml_txt_status:    .text "status"
                  .byte 0
ml_txt_rb:        .text "r-b"
                  .byte 0
ml_txt_c:         .text "c"
                  .byte 0
ml_txt_15:        .text "15"
                  .byte 0
ml_txt_2:         .text "2"
                  .byte 0
ml_txt_0:         .text "0"
                  .byte 0
ml_txt_1:         .text "1"
                  .byte 0
ml_txt_list:      .text "list"
                  .byte 0
ml_txt_public:    .text "public"
                  .byte 0
ml_txt_private:   .text "private"
                  .byte 0
ml_probe:         .text "http://www.chat64.nl/connectivity.php"
                  .byte 0
ml_path_conn:     .text "/connectivity.php"
                  .byte 0
ml_path_reg:      .text "/getRegistration.php"
                  .byte 0
ml_path_users:    .text "/listUsers.php"
                  .byte 0
ml_path_insert:   .text "/insertMessage.php"
                  .byte 0
ml_path_read:     .text "/readAllMessages.php"
                  .byte 0
ml_path_admin:    .text "/readAdminMessages.php"
                  .byte 0
ml_body_conn:     .text "checkcon=1"
                  .byte 0
ml_body_list:     .text "regid="
                  .byte 0
ml_k_macaddr:     .text "macaddress="
                  .byte 0
ml_k_mac:         .text "mac="
                  .byte 0
ml_k_regid:       .text "regid="
                  .byte 0
ml_k_nick:        .text "nickname="
                  .byte 0
ml_k_version:     .text "version="
                  .byte 0
ml_k_pagesize:    .text "pagesize="
                  .byte 0
ml_k_page:        .text "page="
                  .byte 0
ml_k_call:        .text "call="
                  .byte 0
ml_k_sender:      .text "sendername="
                  .byte 0
ml_k_retry:       .text "retryCount="
                  .byte 0
ml_k_recip:       .text "recipientname="
                  .byte 0
ml_k_message:     .text "message="
                  .byte 0
ml_k_lastmsg:     .text "lastmessage="
                  .byte 0
ml_k_lastpriv:    .text "lastprivate="
                  .byte 0
ml_k_prevpriv:    .text "previousPrivate="
                  .byte 0
ml_k_type:        .text "type="
                  .byte 0
ml_k_rom:         .text "rom="
                  .byte 0
ml_k_t:           .text "t="
                  .byte 0
ml_k_line:        .text "line="
                  .byte 0
ml_k_last:        .text "last="
                  .byte 0
ml_key_rowid:     .text "rowid"
                  .byte 0
ml_key_message:   .text "message"
                  .byte 0
ml_key_lines:     .text "lines"
                  .byte 0
ml_key_pm:        .text "pm"
                  .byte 0
ml_def_mac:       .text "0000000000"
                  .byte 0
ml_def_reg:       .text "unregistered!"
                  .byte 0
ml_def_nick:      .text "empty"
                  .byte 0
ml_def_server:    .text "www.chat64.nl"
                  .byte 0
ml_def_conf:      .text "empty"
                  .byte 0
ml_def_time:      .text "+0"
                  .byte 0

// SETNAM expects PETSCII. Unshifted letters are $41-$5A.
.encoding "petscii_mixed"
ml_cfgname_r:     .text "chat64cfg,s,r"
.label ml_cfgname_len = *-ml_cfgname_r
ml_cfgname_w:     .text "chat64cfg,s,w"
.label ml_cfgname_w_len = *-ml_cfgname_w
ml_scratch:       .text "s:chat64cfg"
.label ml_scratch_len = *-ml_scratch

ml_b64_chars:
    .text "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"

ml_screen_to_ascii:
    .byte 64,97,98,99,100,101,102,103,104,105
    .byte 106,107,108,109,110,111,112,113,114,115
    .byte 116,117,118,119,120,121,122,91,92,93
    .byte 94,95,32,33,34,125,36,37,38,39
    .byte 40,41,42,43,44,45,46,47,48,49
    .byte 50,51,52,53,54,55,56,57,58,59
    .byte 60,61,62,63,95,65,66,67,68,69
    .byte 70,71,72,73,74,75,76,77,78,79
    .byte 80,81,82,83,84,85,86,87,88,89
    .byte 90,43,32,124,32,32,32,32,32,32
    .byte 95,32,32,32,32,32,32,32,32,32
    .byte 32,95,32,32,32,32,32,32,32,32
    .byte 32,32,32,32,32,32,32,32,32

ml_ascii_to_screen:
    .byte 0,1,2,3,4,5,6,7,8,9,10
    .byte 11,12,13,14,15,16,17,18,19,20,21
    .byte 22,23,24,25,26,27,28,29,30,31,32
    .byte 33,34,35,36,37,38,39,40,41,42,43
    .byte 44,45,46,47,48,49,50,51,52,53,54
    .byte 55,56,57,58,59,60,61,62,63,0,65
    .byte 66,67,68,69,70,71,72,73,74,75,76
    .byte 77,78,79,80,81,82,83,84,85,86,87
    .byte 88,89,90,27,92,29,30,100,39,1,2
    .byte 3,4,5,6,7,8,9,10,11,12,13
    .byte 14,15,16,17,18,19,20,21,22,23,24
    .byte 25,26,27,93,35,64,32,32
