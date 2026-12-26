# mdns

[Back to summary](README.md)

| | |
| --- | --- |
| Branch | `opt/mdns` |
| Commit | `76790d86` `mdns: build the component with -Os` |
| Component | `components/mdns/` |
| Parent | `8d7c217d` |

## Change

The firmware sdkconfig selects `CONFIG_COMPILER_OPTIMIZATION_DEBUG`, so debug and release
builds both compile mDNS with `-Og`. Compile the mDNS component target with `-Os` instead,
in every build type. The source and logic do not change; the mDNS task may run a little
slower.

Files changed: `components/mdns/CMakeLists.txt` (+4).

## Results

Release build, `freenove-esp32-s3-wroom-1`:

| Metric | Before | After | Delta |
| --- | ---: | ---: | ---: |
| Flash | 4,641,969 B | 4,639,685 B | −2,284 B |
| RAM | 102,884 B | 102,876 B | −8 B |

- mDNS functions in the ELF: 31,830 → 28,153 B (−3,677 B).
- `.flash.rodata` 965,652 → 965,684 B (+32 B); `.xt.lit` −24 B; `.xt.prop` −36 B.
- RAM change is 8 B of BSS alignment padding. `.dram0.data` and `.iram0.text` unchanged.
- The rest of the net change is link-order drift: after CMake regenerated the link line,
  function text in unchanged objects grew by 1,495 B (mostly gumbo relaxation).

## Verification

- `compile_commands.json` lists `-Og ... -Os` for all four mDNS sources; the saved opt
  ELF's DWARF producer for `mdns.c` shows `-ggdb -Og -Os -std=gnu17`, so `-Os` wins.
- Build is clean (no warnings).
- Not flashed to hardware; C64 not checked.
