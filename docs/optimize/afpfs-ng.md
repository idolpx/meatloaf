# afpfs-ng optimization

Branch: `opt/afpfs-ng`. Base: fresh release build of the layer tip with the
current `platformio.ini` (parent 4,724,125 B Flash, 104,300 B RAM, which
includes afpfs-ng because `DISABLE_AFP` is not set for the reference board).

## Change

Compile the vendored `afpfs-ng` component with `-Os`. The firmware `sdkconfig`
selects `CONFIG_COMPILER_OPTIMIZATION_DEBUG`, so debug and release builds
compile afpfs-ng with `-Og`; `-Os` overrides it on the component target.
`compile_commands.json` is removed by PlatformIO when `platformio.ini` is
restored, but the afpfs-ng symbol shrink (below) confirms the flag took
effect. No source files were changed.

## Result (release, freenove-esp32-s3-wroom-1)

| Value | Base | Opt | Delta |
| --- | ---: | ---: | ---: |
| Flash (PlatformIO) | 4,724,125 B | 4,720,053 B | -4,072 B |
| RAM (PlatformIO) | 104,300 B | 104,284 B | -16 B |
| `.flash.text` | 3,555,566 B | 3,551,622 B | -3,944 B |
| `.flash.rodata` | 988,904 B | 988,776 B | -128 B |
| `.iram0.text` | 122,471 B | 122,471 B | 0 B |
| `.dram0.data` | 56,156 B | 56,156 B | 0 B |
| `.dram0.bss` | 48,144 B | 48,128 B | -16 B |
| `.xt.lit` | 11,088 B | 11,080 B | -8 B |
| `.xt.prop` | 408,936 B | 408,924 B | -12 B |

afpfs-ng symbols in the ELF: 62,786 B -> 58,790 B (-3,996 B). The rest of
the net change is link-order drift: +108 B in other symbols and -184 B of
unnamed literal-pool and alignment bytes; -3,996 + 108 - 184 = -4,072 B.

Warnings: 35 baseline, identical (no new warnings).

## Verification

- Build only. No behavior change: only the compile optimization level changed;
  the same source compiles to the same logic.
- Not flashed to hardware; C64 not checked.
