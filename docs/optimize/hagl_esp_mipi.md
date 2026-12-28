# hagl_esp_mipi optimization

Branch: `opt/hagl_esp_mipi`. Base: fresh release build of current `main` on
`freenove-esp32-s3-wroom-1` (4,284,717 B Flash, 102,212 B RAM, 35 warnings).

## Change

Compile the `hagl_esp_mipi` component target with `-Os` in its
`CMakeLists.txt`. No source or behavior changed.

The reference board does not define `PIN_TFT_MOSI`, so the linker keeps 0
bytes of this HAL in the reference image. The change applies to boards with
the MIPI/SH1106-style display HAL enabled. `compile_commands.json` confirms
`hagl_hal_single.c` is compiled with `-Og -Os`.

## Result

Reference release totals and warnings are unchanged by this branch alone
(0 linked bytes). Display behavior is unchanged; display speed was not
measured.

## Verification

No source changed. Not flashed to hardware; C64 not checked.
