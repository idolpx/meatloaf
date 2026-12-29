# retropixels optimization

Branch: `opt/retropixels`. Base: fresh release build of current `main` on
`freenove-esp32-s3-wroom-1` (4,284,717 B Flash, 102,212 B RAM, 35 warnings).

## Change

Compile the `retropixels` component target with `-Os` in its `CMakeLists.txt`.
No source or behavior changed.

The current `platformio.ini` and `platformio.ini.sample` define
`DISABLE_RETROPIXELS` in `[env]`, so the `retropixels:` encoder is not linked
in the reference image (0 `retropixels` symbols). Builds that remove the gate
now compile the converter for size instead of `-Og`. `compile_commands.json`
confirms `Converter.cpp` is compiled with `-Og -Os`.

## Result

Reference release totals and warnings are unchanged by this branch alone
(0 linked bytes). Image conversion output is unchanged; conversion speed was
not measured.

## Verification

No source changed. Not flashed to hardware; C64 not checked.
