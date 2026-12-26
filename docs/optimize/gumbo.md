# gumbo

[Back to summary](README.md)

| | |
| --- | --- |
| Branch | `opt/gumbo` |
| Commit | `99130544` `gumbo: replace gperf char-ref table with compact sorted table` |
| Component | `components/gumbo/` |
| Parent | `8d7c217d` |

## Change

The gperf table stored 2,231 HTML named character references in a 12,647-slot wordlist
(about 151 KB), a 12,647-byte length table and an 18.9 KB string pool, about 183 KB of
`.rodata` in total. The same names and codepoints now live in a sorted table with a
binary search.

Files changed: `components/gumbo/char_ref_gperf.c` (+2,418 / −11,114).

## Results

Release build, `freenove-esp32-s3-wroom-1`:

| Metric | Before | After | Delta |
| --- | ---: | ---: | ---: |
| Flash | 4,642,297 B | 4,503,901 B | −138,396 B |
| RAM | 102,884 B | 102,884 B | 0 |

`.iram0.text`, `.dram0.data` and `.dram0.bss` are unchanged in the recorded build.

A later rebuild of the same commit (the saved snapshot for symbol comparison) measured
4,505,285 B Flash and 102,892 B RAM (+8 B of BSS alignment padding). The difference is
link-order drift; the recorded result is the first build above.

## Verification

Old and new lookups were compared on the host for all 2,231 entries, all their prefixes
and all their suffixes, and 200,000 random strings: identical results. Not flashed to
hardware; C64 not checked.
