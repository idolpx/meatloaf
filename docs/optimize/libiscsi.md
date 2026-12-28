# libiscsi optimization

Branch: `opt/libiscsi`. Base: fresh release build of current `main` on
`freenove-esp32-s3-wroom-1` (4,284,717 B Flash, 102,212 B RAM, 35 warnings).

## Change

Compile the `libiscsi` component target with `-Os` in its `CMakeLists.txt`.
No source or behavior changed.

The current `platformio.ini` and `platformio.ini.sample` define
`DISABLE_ISCSI` in `[env]`, so the iSCSI filesystem is not linked in the
reference image (0 `libiscsi` symbols). Builds that remove the gate to enable
`iscsi://` now compile the library for size instead of `-Og`.
`compile_commands.json` confirms `lib/init.c` is compiled with `-Og -Os`.

## Result

Reference release totals and warnings are unchanged by this branch alone
(0 linked bytes). iSCSI behavior is unchanged; transfer speed was not
measured.

## Verification

No source changed. Not flashed to hardware; C64 not checked.
