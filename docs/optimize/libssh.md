# libssh

[Back to summary](README.md)

| | |
| --- | --- |
| Branch | `opt/libssh` |
| Commit | `01d37e0c` `libssh: pack the ed25519 base-point table` |
| Component | `components/libssh/` |
| Parent | `8d7c217d` |

## Change

`ge25519_base_multiples_affine` stored 425 affine points as `ge25519_aff`, where each
`fe25519` is `uint32_t v[32]` that holds one byte per slot (256 B per point). Store the
same 425 points as 64 packed bytes (`x[32]` then `y[32]`) and unpack the selected point in
`choose_t` with `fe25519_unpack`. Base-point multiplication now unpacks the table on every
use, so ed25519 signing is slightly slower.

Files changed: `src/external/ge25519.c`, `src/external/ge25519_base.data`
(+456 / −865).

## Results

Release build, `freenove-esp32-s3-wroom-1`:

| Metric | Before | After | Delta |
| --- | ---: | ---: | ---: |
| Flash | 4,642,261 B | 4,560,801 B | −81,460 B |
| RAM | 102,884 B | 102,884 B | 0 |

- `.flash.rodata` 965,636 → 884,036 B (−81,600 B); the table is 108,800 → 27,200 B
  (`0x1a900` → `0x6a40`).
- `.flash.text` 3,499,102 → 3,499,242 B (+140 B): `choose_t` 220 → 342 B (+122 B), new
  `cmov_packed` 44 B, `cmov_aff` 34 B removed; the remaining 8 B is alignment drift.
- `.iram0.text` 120,819 B unchanged.

## Verification

- On the host, old and new `ge25519_scalarmult_base()` return the same packed point for
  300 scalars (random plus edge values).
- The packed table bytes were checked to have the high bit clear in every coordinate's
  last byte, so `fe25519_unpack` produces the same limbs as the old direct initializers.
- Not flashed to hardware; C64 not checked.
