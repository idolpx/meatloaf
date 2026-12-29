# hagl optimization

Branch: `opt/hagl`. Base: fresh release build of current `main` on
`freenove-esp32-s3-wroom-1` (4,284,717 B Flash, 102,212 B RAM, 35 warnings).

## Change

Compile the `hagl` component target with `-Os`. The component build file adds
`target_compile_options(${COMPONENT_LIB} PRIVATE -Os)` inside its
`ESP_PLATFORM` branch. No source or behavior changed.

The reference board `freenove-esp32-s3-wroom-1` does not define
`PIN_TFT_MOSI`, so `lib/display/lcd.cpp` compiles its stub and the linker
keeps 0 bytes of `hagl` in the reference image. The change applies to display
boards whose pinmap defines `PIN_TFT_MOSI` (for example `esp32-1732s019` and
`pocket-dongle-s3`), where HAGL drawing and JPEG decode code is linked.
`compile_commands.json` confirms `hagl.c` is compiled with `-Og -Os`.

## Result

Reference release totals and warnings are unchanged by this branch alone
(0 linked bytes). The combined build of the remaining-component changes
measured 4,241,525 B Flash and 102,204 B RAM; that change comes from
`opt/nlohmann`. Display behavior is unchanged; display speed was not measured.

## Verification

No source changed. Not flashed to hardware; C64 not checked.
