# esp_littlefs optimization

Branch: `opt/esp_littlefs`. Base: fresh release build of the layer tip with the
current `platformio.ini` (parent 4,724,125 B Flash, 104,300 B RAM).

## Change

Compile the vendored `esp_littlefs` component with `-Os`. The firmware `sdkconfig`
selects `CONFIG_COMPILER_OPTIMIZATION_DEBUG`, so debug and release builds compile
esp_littlefs with `-Og`; `-Os` overrides it on the component target.
`compile_commands.json` is removed by PlatformIO when `platformio.ini` is
restored, but the esp_littlefs symbol shrink (below) confirms the flag took
effect. No source files were changed.

## Result (release, freenove-esp32-s3-wroom-1)

| Value | Base | Opt | Delta |
| --- | ---: | ---: | ---: |
| Flash (PlatformIO) | 4,724,125 B | 4,720,761 B | −3,364 B |
| RAM (PlatformIO) | 104,300 B | 104,292 B | −8 B |
| `.flash.text` | 3,555,566 B | 3,552,618 B | −2,948 B |
| `.flash.rodata` | 988,904 B | 988,488 B | −416 B |
| `.iram0.text` | 122,471 B | 122,471 B | 0 B |
| `.dram0.data` | 56,156 B | 56,156 B | 0 B |
| `.dram0.bss` | 48,144 B | 48,136 B | −8 B |
| `.xt.lit` | 11,088 B | 11,096 B | +8 B |
| `.xt.prop` | 408,936 B | 408,948 B | +12 B |

esp_littlefs symbols in the ELF: 25,828 B -> 22,931 B (−2,897 B). 55 symbols
were removed (7,511 B) and 18 were added (1,885 B); 101 symbols were resized.
The rest of the net change is link-order drift: +67 B in other symbols and
−534 B of unnamed literal-pool and alignment bytes; −2,897 + 67 − 534 = −3,364 B.

Warnings: 35 baseline, identical (no new warnings).

## Verification

- Build only. No behavior change: only the compile optimization level changed;
  the same source compiles to the same logic.
- Not flashed to hardware; C64 not checked.
