# zstd

[Back to summary](README.md)

| | |
| --- | --- |
| Branch | `opt/zstd` |
| Commit | `2355c025` `zstd: build only one Huffman and sequence decoder` |
| Component | `components/zstd/` |
| Parent | `8d7c217d` |

## Change

The vendored zstd builds every decoder variant. Set three compile-time options on the
component target in `components/zstd/CMakeLists.txt`:

- `HUF_DISABLE_FAST_DECODE=1`: the fast Huffman loop is 64-bit only, so on the 32-bit
  target `HUF_DecompressFastArgs_init()` returns 0 at once and the loop never runs.
- `HUF_FORCE_DECOMPRESS_X1=1`: one Huffman decoder instead of X1 and X2.
- `ZSTD_FORCE_DECOMPRESS_SEQUENCES_SHORT=1`: one sequence decoder instead of short,
  split-literal-buffer and long.

All three variants decode the same streams to the same bytes. Large literal blocks and
files with long histories may decode a little slower.

Files changed: `components/zstd/CMakeLists.txt` (+14).

## Results

Release build, `freenove-esp32-s3-wroom-1`:

| Metric | Before | After | Delta |
| --- | ---: | ---: | ---: |
| Flash | 4,642,509 B | 4,622,429 B | −20,080 B |
| RAM | 102,892 B | 102,884 B | −8 B |

- `.flash.text` −19,296 B; `.flash.rodata` −784 B; `.xt.lit` −288 B; `.xt.prop` −432 B.
- RAM change is 8 B of BSS alignment padding. `.iram0.text` and `.dram0.data` unchanged.
- A second rebuild after CMake reordered the component link line measured 4,624,057 B:
  +1,628 B of unrelated gumbo linker-relaxation drift with the same object files.

## Verification

Host differential test with the reference decoder over a 416-frame corpus: one-shot and
streaming, many input and output chunk sizes, and a 24 MB long-history frame. Both builds
decode every frame to the same bytes: 13,997 checks, 0 failures each. Not flashed to
hardware; C64 not checked.
