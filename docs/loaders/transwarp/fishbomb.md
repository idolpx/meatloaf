# Fishbomb (Transwarp test image)

`/sd/loaders/transwarp/fishbomb_sidea_bugfixed_easter_egg.d64` is a Transwarp-format disk. It moved from `/sd/loaders/krill` to the new `/sd/loaders/transwarp` directory on 2026-12-26. The official Side B image is on the board at `/sd/loaders/transwarp/fishbomb_sideb.d64` (MD5 `38b26421906c35301ece285187b4c50d`); its directory entry 0 is a PRG named `,+` at T1/S0, 15 blocks, which Fishbomb requests through Krill r192 after asking for the disk swap.

- The `FISHBOMB` and `TRANSWARP V0.86` directory entries point at the same boot chain (T18/S10).
- `SLOWBOMB` points at T3/S0 and has not been tested.
- The disk sends the Transwarp `M-E $0205` boot and trampoline commands. Meatloaf's Transwarp loader handles the boot stream, trampoline stages A/B/C, directory response and payload streams; see [../transwarp.md](../transwarp.md).

## Hardware result (2026-12-29)

Firmware: `lolin-d32-pro` build `1.4.114bf7d3` (152 bytes IRAM free). Boot and payload logs:

```text
transwarp: boot TS[18/10] done blocks[29] where[0] blk[30] byte[0] lines[03] t[...]
transwarp: trampoline A[0:60] B[0:559] dir[1:98:00 11 ED 00 04 E8 93 A6] C[0:813] post[1:0:166] fname[...]
```

- All 166 payload blocks transferred without a `postErr`. The 36 KB C64 dump from `$0400` differed from the reference Fishbomb image in 104 bytes: 92 in `$0400-$93E8` and 12 at `$93EC-$93F3` and `$93FC-$93FF`.
- With the default active virtual devices, Fishbomb displayed `ERROR: Failed to mute device #16.`; with `#16` inactive the screen showed `ERROR: Failed to mute device #29.`
- With all other virtual devices slept from the console (`iec sleep 4,9,10,11,12,13,14,15,16,29,30`), Fishbomb passed the mute/check stage, started Krill r192 (`M-E $0209 crc[B1F6]`) and requested `iecDrive::open(#8, 0, ",+")` while Side A was mounted.
- **Cause of the `",+"` failure:** Fishbomb is waiting for the disk swap and asking for Side B's first directory entry, named literally `,+`; the loader is not at fault. Meatloaf's Krill server queues the raw Krill filename as a CBM OPEN, and `parseOpenSpec()` treated the comma as a CBM OPEN option separator, producing an empty name and `33,INVALID FILENAME`. With the fix that marks Krill named opens as raw directory names (`m_rawFilenameOpen`), the same open on Side A gives `62,FILE NOT FOUND` as expected, and after mounting `/sd/loaders/transwarp/fishbomb_sideb.d64` the log shows `name[,+]`, `pathInStream[,+]` and `Stream created for file ... pathInStream[,+]`. Fishbomb then opened Side B streams during its first pass, including `%` and other raw names, with no `33,INVALID FILENAME` or `Error: empty file name` lines. Raw-name lookup also bypasses `MFile::cd()`, so the literal Side B entry `T:` stays inside the mounted image (`pathInStream[t:]`, `seekPath(): blocks[16] size[4064]`) instead of being read as a URL scheme and escaping to host `t:/`. Raw lookups use `MFSOwner::FileRawName()`, which skips the CBM `/ :` cleanup (moved to `PeoplesUrlParser::normalizeLookupPath()`) so leading colons such as `: .*` are kept; normal lookups keep the cleanup.
- **Side B playback and loop:** the rerun loaded all 37 Side B stream requests in the first pass (from `,+` at board log 37.03 to the last request, `\xf4  *` (4,826 bytes), at 365.88). The `: .*` request at 327.58 matched entry 34 (`: .'-...`) with `pathInStream[: .*]`, `seekPath(): blocks[39] size[9906]`, and a 9,906-byte stream. There were no `FILE NOT FOUND` replies after the Side B mount and no `33,INVALID FILENAME`, `block send failed`, `request wait failed`, `transfer failed` or `read(): Error` lines.
- **Ending and loop:** after the last first-pass file the demo did not return to BASIC. The next pass started at board log 401.64, 35.8 s after the last first-pass request and about 6 minutes after the first pass began, and opened 25 streams before the capture ended. Sampled frames across the loop boundary showed normal graphics, a pure black frame at 09:05:23 (about 22 s after the last request), and new monochrome then green graphics at 09:05:48 and 09:05:58 after the second pass began. The earlier continuous capture showed the fade through dim fragments to black over about 20 s (with brief bright green/white bands).
- **VDrive result (negative):** with `VD+` set on device #8 and Side A mounted through the drive DOS `CD` command, the Side A VDrive opened `*` and the Transwarp boot stream ran (`boot TS[18/10] done blocks[29]`). The next binary drive-memory command (`M-R $0159 ...`, 41 bytes) was routed to VDrive, which logged `M-R 0159 77 (might need TDE)`, and the C64 stopped. The Krill r192 session and its `,+` open were not reached. The VDrive raw-name helper is implemented but not reached or verified in this hardware test.

## Untested

- Any configuration other than the Side A boot followed by the Side B swap above.
- Fishbomb with VDrive enabled (`VD+`): it stalls before Krill in the Transwarp drive-memory command path.
- `SLOWBOMB`.
