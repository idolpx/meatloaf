# C64 OS 1.08 Media and CFS Write Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** C64 OS 1.08 boots from DHD, FD, plain DNP and IDE64 `.hdd` images, partitions list and change on all of them, and C64 OS can write to a `.hdd`.

**Architecture:** DOS-layer fixes first (`$=P`, CFS `G-P`, CMD/DNP identity through the existing `memoryIdentity()` overlay), then a console `cp -r` to build the 1.08 images, then CFS write in `HDDMStream`/`HDDMFile` mirroring the D64 write path, reference fusecfs 2.0.4.

**Tech Stack:** ESP-IDF/PlatformIO C++, Unity native tests, fujiloaf-rev0 + C64 Ultimate.

**Spec:** `docs/superpowers/specs/2026-11-30-c64os-108-media-and-cfs-write-design.md`

## Global Constraints

- Builds: `pgrep -f "[p]io run"` first, `PATH=~/.platformio/penv/bin:$PATH pio ...`, output to a file; fujiloaf-rev0 must link.
- C64 OS boots: clear the REU marker (`scratchpad/boot.sh` sequence), `iec sleep 30`, image on device 12.
- Never write to `/sd/c64os/c64os.hdd`; hardware write tests use `/sd/c64os/c64os.write.hdd`.
- CFS data sectors are four interleaved 128-byte columns; NEXTS/SLICE bits survive every pointer rewrite.
- `test_hdd_read` hangs on this Mac: CFS write tests go in a NEW suite `test/native/test_hdd_write/`.
- Release the serial capture at the end of every task that used it.

## Review Focus

- Disk full part-way through a CFS write: every claimed sector freed, no directory entry left (Task 8 test).
- A file growing across the 64 KB boundary (tree depth 1 → 2) reads back byte-identical (Task 7 test).
- A directory whose 16 entries are full: the next entry extends the chain via NEXTS (Task 8 test).
- `@:` overwrite of an open-for-read file / scratch of a file C64 OS has open: refuse with 26/63, never corrupt (Task 9 test).
- `cp -r` into an image of a tree with names holding PETSCII graphics (U+E0xx) and spaces (Task 5 hardware check on `os/services/<C6>ILE <CD>ANAGER`).

---

### Task 1: `$=P` lists partitions on DHD, FD and `.hdd`

**Files:** `lib/device/iec/drive.cpp` (the `$` branch in `open()`, ~1412-1425)

- [ ] On local media, a name starting `$=` is passed through unchanged (it is the partition list or a type filter the media resolves), not cleared. Only `$` and `$<digits>` become a plain listing.
- [ ] Build, flash. Hardware via console `use 12` on each of `/sd/c64os/c64os.dhd`, a D1M, `/sd/c64os/c64os.hdd`: `open 0 $=p` + `read 0` shows partition entries (the `.hdd`: a `C64OS` entry with the partition type, not the file list). `$` and `$0` still list files. Restore device 12 to `/sd/c64os/c64os.hdd` and 8 to `/sd/scratch.d64`. Commit.

### Task 2: `G-P` on a `.hdd`

**Files:** `lib/device/iec/drive/dos/open_spec.h/.cpp`, `lib/device/iec/drive/dos/ide64_dos.cpp`, `test/native/test_dos_parse/test_dos_parse.cpp`

**Interfaces:** Produces `void buildPartitionInfo(uint8_t number, uint8_t cmdType, const std::string& name, uint32_t startLba, uint32_t sizeLba, uint8_t out[31])` - the CMD `G-P` record (type at 0, number at 2, name $A0-padded at 3-18, start big-endian 3 bytes at 19-21, size big-endian 3 bytes at 27-29, CR at 30, as `CmdHdDos::cmdGetPartitionInfo()` lays it out today; refactor that function onto it).

- [ ] Test `test_build_partition_info`: number 2, type 1, name "GAMES", start 0x012345, size 0x000800 → bytes at the offsets above, name padded with $A0.
- [ ] Run `pio test -e native -f native/test_dos_parse`: FAIL (undeclared).
- [ ] Implement; `CmdHdDos` uses it (behaviour unchanged); `Ide64Dos::cmdGetPartitionInfo()` answers from `HDDImageRegistry` (selected or requested number; type byte: CFS → $01 "native"-equivalent per fusecfs/IDEDOS if documented, else $01; start/size in 512-byte sectors from the partition entry), 77 for a missing number.
- [ ] Tests pass (expect 38). Commit.

### Task 3: partitions on a multi-partition `.hdd`

- [ ] Find a multi-partition `.hdd` on the SD card (`ls /sd`, `/sd/content/hd/hdd`); if none, copy `c64os v1.09-clean.hdd`-style corpus image there or record that none exists and use VICE-made one per findings.
- [ ] Hardware on device 12: `$=P` lists every partition; `CP2` → `02,PARTITION SELECTED,02`; `$` lists partition 2; `G-P` reports 2; `CP1` back; console `partition` lists and switches. Record in findings. Commit only if code changed.

### Task 4: CMD and DNP answer C64 OS 1.08's identity probe

**Files:** `lib/device/iec/drive/dos/cbm_dos.h/.cpp`, `cmd_dos.h/.cpp`, `ide64_dos.h`, `dos_host.h`, `lib/device/iec/drive.h/.cpp`, test in `test_dos_parse`

**Interfaces:** `struct MemoryIdentity { uint16_t address; const char* bytes; };` and `virtual MemoryIdentity memoryIdentity() const` (replaces the `const char*` form; `{0, nullptr}` = none). `DosHost::dosContainerExtension()` → lowercase extension of the cwd's container (`"dnp"`, `"dhd"`, `"d1m"`, ... or `""`).

- [ ] Test `test_memory_identity_overlay_at_fea4`: `overlayMemoryIdentity("HD", 0xFEA4, 0xFEA4, d, 0, 2)` → `"HD"`; read at $FEA3 count 3 → `?HD`.
- [ ] Implement: Ide64Dos `{0x0000,"IDE64"}`; CmdHdDos `{0xFEA4,"HD"}` for `dhd`, `{0xFEA4,"FD"}` for `d1m/d2m/d4m`; CbmDos `{0xFEA4,"HD"}` when the container is `dnp`, else none.
- [ ] Tests pass; build; flash; `exec m-r` checks on each type. Commit.

### Task 5: `cp -r`

**Files:** `lib/console/Commands/VFSCommands.cpp`

**Interfaces:** `static bool cp_tree(const std::string& src, const std::string& dst, uint64_t* bytes, int* files)` - recursive MFile copy; reads a whole directory listing before descending (one listing per network session, as `rm_path()` notes); creates directories with `mkDir()`; files through `copy_via_mfile()`. `cp -r <src> <dst>` in the `cp` command; ESC cancels.

- [ ] Build, flash. Hardware: `cp -r /sd/c64os/c64os.hdd/os/settings /sd/tmp/settings` matches file-for-file (`ls` both, `hex` one file). `cp -r` of a folder into a new `.dnp` works (MD inside DNP exists). Commit.

### Task 6: 1.08 images

- [ ] Measure the tree: `du`-style total via `cp -r` dry count or `ls` sums of `/sd/c64os/c64os.hdd` root. Decide `.d4m` (fits if ≤ ~3 MB native partition) - record.
- [ ] `exec n0:` / `MD:` create `c64os108.dnp`; `cp -r` root files + all folders from the `.hdd`. Same into `c64os108.dhd` (`N0:` + `partition:create,SYSTEMOS,nat,<tracks>`), and `.d4m` if it fits.
- [ ] Boot each on device 12 twice to the desktop (boot.sh). Screenshots to `docs/superpowers/findings/`. Fix-forward any blocker (test where natively reachable), ledger each. Commit.

### Task 7: CFS writer core - bitmaps and data tree

**Files:** Create `lib/meatloaf/media/hd/hdd_write.cpp` (writer half of `HDDMStream`); modify `hdd.h`; Create `test/native/test_hdd_write/{test_hdd_write.cpp,engine_sources.cpp,cfs_fixture.h}`

**Interfaces (produces, all `HDDMStream` members):**
- `bool writeSector(uint32_t lba, const uint8_t* buf)`
- `uint32_t allocSector(uint32_t nearLba)` / `void freeSector(uint32_t lba)` (0 = full); active bitmap per the root-dir BITMAP bit and fusecfs's rule for the two bitmap sectors of a group; invalidates `blocks_free_valid`.
- `bool writeData(uint32_t pos, const uint8_t* buf, uint32_t n)` - into the open file's tree, growing depth at 64 KB × (8^d-1)/7 boundaries, interleaving columns on store.
- Fixture `cfs_fixture.h`: `std::string makeCfsImage(const char* path, uint32_t sectors, const char* partName)` - boot sector, partition dir + backup, root dir with label and `%DELETED  FILES%`, bitmaps; layout from fusecfs's mkfs.

- [ ] First, get fusecfs 2.0.4 source (link in `hdd.h`) into `scratchpad/fusecfs/` (untrusted: own dir, read only) and note its allocation, tree-growth, BITMAP and delete procedures in the ledger.
- [ ] Tests (fail first): `test_fixture_reads_back` (read side lists an empty root); `test_alloc_marks_used_and_free_restores`; `test_write_small_file_reads_back`; `test_write_crosses_64k_depth_boundary` (70000 bytes byte-identical); `test_alloc_full_returns_zero`.
- [ ] Implement; pass; mutation-check the bit order and the column interleave (each must fail ≥1 test). Commit.

### Task 8: CFS create, close, scratch

**Interfaces:** `bool beginFileWrite(std::string name)`, `uint32_t writeFileNew(uint8_t*, uint32_t)`, `bool finalizeFileWrite()`, `bool removeFile(std::string path)` - names and semantics as `D64MStream`; `writeFile()` override routes to `writeFileNew`; seekPath in out mode creates (as D64). Entry created CLOSED=0, closed at finalize with size + timestamp (fusecfs packing). Scratch moves the entry to the deleted-files sector per fusecfs (AGE, A-N rename) and frees data + tree sectors.

- [ ] Tests (fail first): `test_create_close_lists_with_size`; `test_unclosed_entry_not_listed` (CLOSED=0 invisible); `test_seventeenth_entry_extends_directory` (NEXTS chain, read side finds all 17); `test_disk_full_mid_write_rolls_back` (bitmap and directory identical to before); `test_scratch_frees_and_records_deleted`; `test_overwrite_at_replaces`.
- [ ] Implement; pass; commit.

### Task 9: rename, MD, RD, MFile wiring

**Interfaces:** `bool renameFile(std::string path, std::string new_name)`, `uint8_t makeDirectory(std::string path)`, `int removeDirectory(std::string path)` (1 removed / 0 not empty / -1 error), as `D64MStream`. `HDDMFile`: `remove()`, `rename()`, `mkDir()`, `rmDir()`, `isWritable = true`, `openForUpdate()`; `Ide64Dos`/`CbmDos` MD/RD/S/R reach them as on DNP.

- [ ] Tests (fail first): `test_rename_keeps_data`; `test_md_creates_label_and_parent`; `test_rd_refuses_non_empty`; `test_rd_removes_empty`; `test_write_refused_on_readonly_partition` (WRITEABLE=0 → false).
- [ ] Implement; pass; `test_disk_write` still 149/154 + 5; build fujiloaf-rev0. Commit.

### Task 10: hardware - C64 OS writes to a `.hdd`

- [ ] `cp /sd/c64os/c64os.hdd /sd/c64os/c64os.write.hdd`; mount on 12; from the console `open 2 test,s,w` / `write` / `close`, `exec s:test`, `exec md:x`, `exec rd:x` - each verified by listing.
- [ ] Boot C64 OS from it, change a setting (e.g. theme/time) and save; reboot; the change persists; boot twice more to the desktop. Screenshot. If fusecfs builds here, read the image with it too; else say so.

### Task 11: record

- [ ] Findings `docs/superpowers/findings/2026-11-30-c64os-108-media-findings.md`; AGENTS.md (Important Notes: CFS write rules, identity table, `cp -r`; update the CFS "read-only" statements in `hdd.h` and `lib/meatloaf/AGENTS.md`); delete the `hdd-write-rel-next` memory's write half (REL remains). Commit.
