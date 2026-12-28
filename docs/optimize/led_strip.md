# led_strip optimization

Branch: `opt/led_strip`. Base: fresh release build of the layer tip with the current
`platformio.ini` (parent 4,724,125 B Flash, 104,300 B RAM).

## Change

Compile the vendored `led_strip` component with `-Os`. The firmware `sdkconfig` selects
`CONFIG_COMPILER_OPTIMIZATION_DEBUG`, so debug and release builds compile led_strip
with `-Og`; `-Os` overrides it on the component target. The linked code is the RMT
backend of the addressable-LED driver (`led_strip_api.c`, `led_strip_rmt_dev.c` and
`led_strip_rmt_encoder.c`). The SPI backend (`led_strip_spi_dev.c`) is compiled but not
linked into the ELF. No source files were changed; LED timing comes from the RMT
hardware using the configured symbol durations. Runtime speed was not measured.

`compile_commands.json` lists `-Og -Os` for all four compiled led_strip sources
(`led_strip_api.c`, `led_strip_rmt_dev.c`, `led_strip_rmt_encoder.c` and
`led_strip_spi_dev.c`) before PlatformIO removes it on `platformio.ini` restore.

## Result (release, freenove-esp32-s3-wroom-1)

| Value | Base | Opt | Delta |
| --- | ---: | ---: | ---: |
| Flash (PlatformIO) | 4,724,125 B | 4,723,725 B | −400 B |
| RAM (PlatformIO) | 104,300 B | 104,292 B | −8 B |
| `.flash.text` | 3,555,566 B | 3,555,246 B | −320 B |
| `.flash.rodata` | 988,904 B | 988,824 B | −80 B |
| `.iram0.text` | 122,471 B | 122,471 B | 0 B |
| `.dram0.data` | 56,156 B | 56,156 B | 0 B |
| `.dram0.bss` | 48,144 B | 48,136 B | −8 B |
| `.xt.lit` | 11,088 B | 11,088 B | 0 B |
| `.xt.prop` | 408,936 B | 408,936 B | 0 B |

led_strip symbols in the ELF: 2,549 B -> 1,984 B (−565 B). No symbols were removed or
added; 8 of the 13 functions were resized (net −565 B) and 5 stayed the same. Largest
changes: `rmt_new_led_strip_encoder` 834 → 500 B, `led_strip_new_rmt_device`
734 → 580 B, `led_strip_rmt_refresh` 223 → 191 B, `led_strip_rmt_set_pixel_rgbw`
145 → 127 B, `led_strip_rmt_del` 118 → 106 B, `rmt_encode_led_strip` 117 → 105 B,
`led_strip_rmt_set_pixel` 112 → 108 B, `rmt_led_strip_encoder_reset` 27 → 28 B.
The rest of the net change is link-order drift: +120 B in other text symbols and −26 B
in other data symbols (one 26 B local `__func__$0` string symbol removed), net +94 B;
plus +71 B of unnamed literal-pool, rodata and alignment bytes;
−565 + 94 + 71 = −400 B. The 754 BSS symbols keep the same total size (48,095 B);
`.dram0.bss` shrank by 8 B from alignment padding, so RAM is −8 B. All `.iram0.text`
symbols are unchanged except one ESP-IDF symbol (`s_select_best_tuning_config`
64 → 27 B from linker relaxation); the IRAM fast-loader symbols are unchanged.

Warnings: 35 baseline, identical warning lines (no new warnings).

## Verification

- `compile_commands.json` lists `-Og -Os` for all four compiled led_strip sources. The
  lz4 sources list only `-Og`, so no flag from another branch leaked into this build.
- Host differential test: compiled the three linked sources with host stubs for the
  RMT driver APIs at -Og and -Os (MinGW gcc) and compared 405 lines of output: byte
  encoder timing configs for WS2812 and SK6812 at 9 resolutions, reset symbols,
  encoder state transitions and reset, error and cleanup paths, device TX-channel
  configs (clock, GPIO, memory, resolution, DMA, invert), pixel packing for GRB,
  RGB, RGBW, GRBW and a custom 4-component format, HSV conversion, clear and delete.
  The -Og and -Os outputs were identical (diff empty); both runs exited 0. Timing
  was not measured.
- Hardware check (2026-12-27, fujiloaf-rev0 on COM7, debug build, serial 2,000,000
  baud): flashed this branch build (`v20260313-1491-g3995298b`). `ps` lists the
  `display_rgb` task. The console ran `led` (usage), `led activity`, `led progress 50`,
  `led send`, `led receive`, `led status 3`, `led brightness * 255`, `led idle`,
  `led count 3` and `led count 5` (count restored to 5); no RMT or LED error lines
  appeared during these commands or after `reboot`, which returned to the console;
  the boot log also has one pre-existing `gpio_install_isr_service` error line.
  The user confirmed that the 5-LED strip shows the rotating pastel idle colours.
- C64 not checked.
