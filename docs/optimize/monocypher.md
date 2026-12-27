# monocypher optimization

Branch: `opt/monocypher`. Base: fresh release build of the layer tip with the
current `platformio.ini` (parent 4,724,125 B Flash, 104,300 B RAM).

## Change

Compile the vendored `monocypher` component with `-Os`. The firmware `sdkconfig`
selects `CONFIG_COMPILER_OPTIMIZATION_DEBUG`, so debug and release builds compile
monocypher with `-Og`; `-Os` overrides it on the component target. The linked code
is the Ed25519 signature, SHA-512/HMAC/HKDF, X25519, ChaCha20 and Poly1305 paths
used by the AirPlay/Cast HAP code; the BLAKE2b, Argon2, AEAD and Elligator paths
stay out of the ELF. The component has no size option that fits the linked code.
`compile_commands.json` lists `-Og -Os` for `monocypher.c` and
`monocypher-ed25519.c` before PlatformIO removes it on `platformio.ini` restore.
No source files were changed; the cryptographic routines may run a little slower.

## Result (release, freenove-esp32-s3-wroom-1)

| Value | Base | Opt | Delta |
| --- | ---: | ---: | ---: |
| Flash (PlatformIO) | 4,724,125 B | 4,721,025 B | −3,100 B |
| RAM (PlatformIO) | 104,300 B | 104,292 B | −8 B |
| `.flash.text` | 3,555,566 B | 3,552,466 B | −3,100 B |
| `.flash.rodata` | 988,904 B | 988,904 B | 0 B |
| `.iram0.text` | 122,471 B | 122,471 B | 0 B |
| `.dram0.data` | 56,156 B | 56,156 B | 0 B |
| `.dram0.bss` | 48,144 B | 48,136 B | −8 B |
| `.xt.lit` | 11,088 B | 11,064 B | −24 B |
| `.xt.prop` | 408,936 B | 408,900 B | −36 B |

monocypher symbols in the ELF: 23,599 B -> 20,095 B (−3,504 B). 20 symbols
were removed (935 B), 3 were added (599 B), and 60 symbols were resized (net
−3,168 B; largest: `fe_mul` 4,432 → 2,865 B, `fe_sq` 2,504 → 1,642 B,
`chacha20_rounds` 723 → 484 B). The rest of the net change is link-order drift:
+133 B in other text symbols and +271 B of unnamed literal-pool and alignment
bytes; −3,504 + 133 + 271 = −3,100 B. The RAM change is 8 B of BSS alignment
padding; BSS symbols do not change.

Warnings: 35 baseline, identical (no new warnings).

## Verification

- Host differential test: `-Og` and `-Os` builds of `monocypher.c` and
  `monocypher-ed25519.c` (MinGW gcc, x86_64) produced identical output for 40
  deterministic inputs covering SHA-512, HMAC, HKDF, X25519, Ed25519 key pair, sign and
  check (valid and tampered), ChaCha20-IETF in place, and Poly1305 direct and chunked.
  All 40 valid signatures verified and all 40 tampered signatures were rejected.
- No behavior change: only the compile optimization level changed; the same source
  compiles to the same logic.
- Not flashed to hardware; C64 not checked.
