# fsplib optimization

Branch: `opt/fsplib`. Base: fresh release build of the layer tip with the
current `platformio.ini` (parent 4,724,125 B Flash, 104,300 B RAM).

## Change

Compile the vendored `fsplib` component with `-Os`. The firmware `sdkconfig`
selects `CONFIG_COMPILER_OPTIMIZATION_DEBUG`, so debug and release builds compile
fsplib with `-Og`; `-Os` overrides it on the component target. The linked code is
the FSP v2 protocol client used by the `fsp://` network handler. No source files
were changed; FSP transfers may run a little slower.

`compile_commands.json` lists `-Og -Os` for both fsplib sources (`fsplib.c` and
`lock.c`) before PlatformIO removes it on `platformio.ini` restore.

## Result (release, freenove-esp32-s3-wroom-1)

| Value | Base | Opt | Delta |
| --- | ---: | ---: | ---: |
| Flash (PlatformIO) | 4,724,125 B | 4,723,937 B | −188 B |
| RAM (PlatformIO) | 104,300 B | 104,300 B | 0 B |
| `.flash.text` | 3,555,566 B | 3,555,362 B | −204 B |
| `.flash.rodata` | 988,904 B | 988,920 B | +16 B |
| `.iram0.text` | 122,471 B | 122,471 B | 0 B |
| `.dram0.data` | 56,156 B | 56,156 B | 0 B |
| `.dram0.bss` | 48,144 B | 48,144 B | 0 B |
| `.xt.lit` | 11,088 B | 11,096 B | +8 B |
| `.xt.prop` | 408,936 B | 408,948 B | +12 B |

fsplib symbols in the ELF: 5,039 B -> 4,560 B (−479 B). No symbols were removed;
1 symbol was added (898 B: `fsp_transaction` was split into a small entry and
`fsp_transaction$part$0`), and 20 symbols were resized (net −1,377 B; largest:
`fsp_transaction` 958 → 35 B, `fsp_fopen` 302 → 242 B, `fsp_opendir` 359 → 310 B,
`fsp_readdir_native` 293 → 254 B, `fsp_open_session` 448 → 412 B). The rest of
the net change is link-order drift: +108 B in other text symbols and +183 B of
unnamed literal-pool, rodata and alignment bytes; −479 + 108 + 183 = −188 B. The
`.flash.rodata` change is 16 B of unnamed bytes; RAM, `.iram0.text` and BSS
symbols do not change. One ESP-IDF IRAM symbol (`s_select_best_tuning_config`)
shrank by 37 B from linker relaxation; the IRAM fast-loader symbols are unchanged.

Warnings: 35 baseline, identical (no new warnings).

## Verification

- Host differential test: `-Og` and `-Os` builds of the component sources (MinGW
  gcc, x86_64) ran the same harness and produced 10,734 identical output lines
  (return codes, errno values, packet bytes, hashes and parsed fields):
  - 300 FSP packet cases: length edges from 0 to 1,024 bytes, header field
    extremes, writer output bytes and 263 read-valid decodes; for the 263
    packets that wrote successfully, 12 single-byte mutations each,
    truncations, bad checksums and lengths, and oversized packets.
  - 40 directory parsing cases over block sizes 64, 100, 512 and 1,024: FILE,
    DIR, LINK, END and SKIP entries, name lengths 0 to 300 (including newline
    names), truncated tails, invalid positions, and `fsp_readdir_r`/`fsp_readdir`
    plus tell, seek and rewind.
  - File-handle helper cases (34 output lines): `fsp_fopen` NULL arguments, 16
    mode strings and long paths with and without a password; `fsp_fseek`,
    `fsp_ftell`, `fsp_fpurge`, `fsp_fflush` and `fsp_rewind` state paths; and
    the `fsp_transaction` same-packet error.
- The host build stubs `socket`, `connect`, `select`, `send`, `recv`,
  `getaddrinfo` and `gettimeofday`; socket transport and session flows
  (`fsp_open_session`, network transactions) were not run on the host.
- No behavior change: only the compile optimization level changed; the same
  source compiles to the same logic.
- Not flashed to hardware; C64 not checked.
