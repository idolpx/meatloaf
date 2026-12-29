# libnfs

[Back to summary](README.md)

| | |
| --- | --- |
| Branch | `opt/libnfs` |
| Commit | `libnfs: build for size and keep the null verifier read-only` |
| Component | `components/libnfs/` |
| Parent | layer cleanup tip rebased on `main` (fresh release build) |

## Change

The firmware sdkconfig selects `CONFIG_COMPILER_OPTIMIZATION_DEBUG`, so debug and release
builds both compile libnfs with `-Og`. Compile the libnfs component target with `-Os`
instead, in every build type. The source and logic do not change; NFS transfers may run a
little slower.

Make `_null_auth` `const` as well. The 16-byte null verifier moves from `.bss` to
`.rodata`. It is only copied into RPC replies (three assignments in
`components/libnfs/lib/pdu.c`), so behavior does not change.

Files changed: `components/libnfs/CMakeLists.txt` (+5),
`components/libnfs/include/nfsc/libnfs-zdr.h` (+1/−1),
`components/libnfs/lib/libnfs-zdr.c` (+1/−1).

## Results

Release build, `freenove-esp32-s3-wroom-1`:

| Metric | Before | After | Delta |
| --- | ---: | ---: | ---: |
| Flash | 4,645,921 B | 4,632,025 B | −13,896 B |
| RAM | 103,476 B | 103,460 B | −16 B |

- `.flash.text` 3,500,870 → 3,487,966 B (−12,904 B); `.flash.rodata` 965,812 → 964,820 B
  (−992 B); `.xt.lit` +408 B; `.xt.prop` +612 B.
- RAM change is 16 B of BSS alignment padding: `.dram0.bss` 47,736 → 47,720 B.
  `.dram0.data` (55,740 B) and `.iram0.text` (122,471 B) are unchanged.
- libnfs symbols in the ELF: 73,704 → 60,566 B (−13,138 B); raw-nfs4 12,189 → 8,107 B,
  nfs_v3 14,546 → 13,154 B, nfs_v4 13,780 → 12,006 B.
- The rest of the net change is link-order drift: +72 B in libarchive, −384 B in zstd,
  −8 B in lib/www, and −438 B of unnamed literal-pool and alignment bytes;
  −13,138 − 320 − 438 = −13,896 B.
- `_null_auth` moves from `.dram0.bss` to `.flash.rodata` (16 B).
- The parent build is the rebased layer tip on `main`. Its total differs from the recorded
  `8d7c217d` build (4,642,261 B Flash, 102,884 B RAM) because `main` also carries newer
  changes that are not in `8d7c217d` (for example IEC, HTTP and FN config code).

## Verification

- `compile_commands.json` lists `-Og ... -Os` for all 26 libnfs sources; the build is clean
  (no new warnings; the 35 baseline warnings are identical).
- Host differential XDR test (MinGW gcc 16.2 host builds of the current XDR sources at
  `-Og` and `-Os`): 5 messages (NFSv4 `COMPOUND4args`, `GETATTR4result`, `SETATTR4result`,
  NFSv3 `READ3args`, `FSINFO3resok`). Both builds encode identical bytes, decode identical
  fields, and every decode consumes the full buffer. The harness stubs
  `rpc_current_time`, `rpc_set_error` and `rpc_get_error`; it checks the ZDR and generated
  XDR code only, not RPC transport, NFS client logic or S3 hardware.
- No timing was measured.
- Not flashed to hardware; C64 not checked.
