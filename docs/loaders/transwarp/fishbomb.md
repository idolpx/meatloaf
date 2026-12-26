# Fishbomb (Transwarp test image)

`/sd/loaders/transwarp/fishbomb_sidea_bugfixed_easter_egg.d64` is a Transwarp-format disk. It moved from `/sd/loaders/krill` to the new `/sd/loaders/transwarp` directory on 2026-12-26.

- The `FISHBOMB` and `TRANSWARP V0.86` directory entries point at the same boot chain (T18/S10).
- `SLOWBOMB` points at T3/S0.
- The disk sends the Transwarp `M-E $0205` trampoline. There is no Transwarp load protocol implementation, so the disk falls back to standard CBM loading (see [../transwarp.md](../transwarp.md)).
- No full hardware load test of this disk is recorded yet.
