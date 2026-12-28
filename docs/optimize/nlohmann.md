# nlohmann optimization

Branch: `opt/nlohmann`. Base: fresh release build of current `main` on
`freenove-esp32-s3-wroom-1` with the local `pre:os_optimize.py` hook and
`build_type = release` (4,284,717 B Flash, 102,212 B RAM, 35 warnings).

## Change

The ELF contained two full nlohmann template instantiations: one for
`nlohmann::json` (std::allocator) and one for `psram_json` (PsramAllocator).
The parser, lexer, serializer and `basic_json` code were duplicated for both
allocator types. All device JSON now uses the single `psram_json` type:

- `lib/meatloaf/data/json.h` uses `psram_json` for `JSONMStream`.
- The four cast/JSON files (`cast_airplay2_store.cpp`,
  `cast_chromecast_json.cpp`, `cast_sonos_ws.cpp` and
  `cast_youtube_lounge.cpp`) include `mlConfig.h` and use `psram_json`.
  Their duplicate `JSON_ASSERT` blocks are removed; `mlConfig.h` is now the
  single owner of that definition before `<json.hpp>`.
- `os_optimize.py` now also selects `lib/config-ml/`, so `mlConfig.cpp`
  (which contains the main parse/dump instantiations) is compiled with `-Os`
  through the same forced include as the other central-os paths.

All JSON bytes, parse results, errors and dump output are unchanged. On PSRAM
boards JSON nodes now allocate from PSRAM with the existing internal-heap
fallback; this lowers internal heap pressure during cast parsing. Cast
encoding/parsing may be a little slower; speed was not measured. On non-PSRAM
boards and native host builds the allocator falls back to the normal heap.

## Result (release, freenove-esp32-s3-wroom-1)

A later fresh release rebuild of the same combined tree measured 4,239,317 B Flash and
102,212 B RAM (672 B lower Flash), a repeat-build difference; see
[README.md](README.md).

| Value | Base | Opt | Delta |
| --- | ---: | ---: | ---: |
| Flash (PlatformIO) | 4,284,717 B | 4,239,989 B | −44,728 B |
| RAM (PlatformIO) | 102,212 B | 102,212 B | 0 B |
| `.flash.text` | 3,360,678 B | 3,317,758 B | −42,920 B |
| `.flash.rodata` | 746,256 B | 744,448 B | −1,808 B |
| `.iram0.text` | 122,471 B | 122,471 B | 0 B |
| `.dram0.data` | 54,284 B | 54,284 B | 0 B |
| `.dram0.bss` | 47,928 B | 47,928 B | 0 B |
| `.xt.lit` | 10,344 B | 9,472 B | −872 B |
| `.xt.prop` | 368,916 B | 334,512 B | −34,404 B |

Nlohmann-named symbols in the ELF (including weak template symbols) fell from
83,016 B to 40,144 B (−42,872 B). The complete std::allocator set disappeared
(parser 13,671 B, lexer 4,093 B, serializer 4,957 B, `basic_json` 15,699 B,
plus the smaller helpers). The remaining PsramAllocator set also shrank:
parser 13,363 → 10,149 B, lexer 4,029 → 3,040 B, serializer 4,966 → 3,718 B
because `mlConfig.cpp` now uses `-Os`. The rest of the Flash change is
link-order and alignment drift. `.iram0.text` is unchanged.

Warnings: 35 baseline, identical (no new warnings). `compile_commands.json`
lists `-Og -Os` for the component targets and `-Og` for `mlConfig.cpp`, whose
forced include from `os_optimize.py` is applied outside the CMake compile
database; the smaller psram_json symbols in the ELF confirm it took effect.

## Verification

- `pio test -e native -f native/test_cast` passed all 154 cases.
- No JSON data, keys, formatting or behavior changed; only the allocator
  type and the optimization level of `lib/config-ml/` changed.
- Not flashed to hardware; C64 not checked.
