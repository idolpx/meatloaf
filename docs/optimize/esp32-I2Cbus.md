# esp32-I2Cbus optimization

Branch: `opt/esp32-I2Cbus`. Base: fresh release build of current `main` on
`freenove-esp32-s3-wroom-1` (4,284,717 B Flash, 102,212 B RAM, 35 warnings).

## Change

Compile the `esp32-I2Cbus` component target with `-Os` in its
`CMakeLists.txt`. No source or behavior changed.

This helper is only linked when a GPIOX I2C expander (`GPIOX_PCF8575`,
`GPIOX_MCP23017` or `GPIOX_XRA1405`) is selected; none is enabled in the
reference build, so it contributes 0 linked bytes there.
`compile_commands.json` confirms `I2Cbus.cpp` is compiled with `-Og -Os`.

## Result

Reference release totals and warnings are unchanged by this branch alone
(0 linked bytes). Behavior is unchanged; I2C timing was not measured.

## Verification

No source changed. Not flashed to hardware; C64 not checked.
