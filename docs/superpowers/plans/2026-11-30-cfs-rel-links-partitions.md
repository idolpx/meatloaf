# CFS REL, Links and Partition Admin Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** REL files, transparent LNK links, and partition create/delete/pack/default plus new images on IDE64 CFS `.hdd`.

**Architecture:** All CFS code stays in `lib/meatloaf/media/hd/hdd.h/.cpp` (writer section). The drive reaches it through the existing hooks (`createRelStream`, `relStorage`, `Ide64Dos::cmdPartitionAdmin`, `createImage`), mirroring D64 and DHD.

**Tech Stack:** ESP-IDF/PlatformIO C++, Unity native tests, fujiloaf-rev0 + C64 Ultimate.

**Spec:** `docs/superpowers/specs/2026-11-30-cfs-rel-links-partitions-design.md`

## Global Constraints

- Procedures not in the CFS spec follow fusecfs 2.0.4 (`scratchpad/fusecfs`); new rules from the spec cite it.
- Never write to `/sd/c64os/c64os.hdd`; hardware tests use `c64os108.hdd`, `twoparts.hdd` or new images.
- `test_hdd_read` hangs on macOS: new tests go in `test/native/test_hdd_write/`.
- Builds: `pgrep -f "[p]io run"`, one at a time; fujiloaf-rev0 must link; release the serial capture at the end.

## Review Focus

- A link whose target is a directory used in the MIDDLE of a path (`lnk/file`) resolves (Task 2 test).
- `P` past the end of a CFS REL grows it with `$FF` records and answers 50 first, as on D64 (Task 1 test).
- Pack with a partition that runs past the image end leaves it and everything above it unmoved (Task 4 test).
- `partition:create` with no size on a full image answers 72 and changes nothing (Task 3 test).
- `S:` on a link never frees the target's sectors (Task 2 test).

---

### Task 1: REL files on CFS

**Files:** `hdd.h/.cpp`, `test/native/test_hdd_write/test_hdd_write.cpp`

**Interfaces:** Produces `class HDDRelStorage : public RELStorage` (holds `shared_ptr<HDDMStream>`, entry dir lba/slot, tree root); `std::unique_ptr<RELStorage> HDDMStream::relStorage() override` (valid after `seekPath` on a REL); `std::unique_ptr<RELStorage> HDDMStream::createRel(std::string path, uint8_t record_length)`; `std::shared_ptr<MStream> HDDMFile::createRelStream(uint8_t) override` (D64MFile's shape: `in|out` container, take the entry back if `growTo(1)` fails). Internals: `writeData(uint32_t pos, const uint8_t*, uint32_t)` factored out of `writeFile()` and used by both; `readData(pos, buf, n)` = the read path with holes filled per spec.

- [ ] Tests (fail first): `test_rel_create_has_one_ff_record` (entry type `REL`, `$13` = len, size 3 bytes = len; record 1 reads `FF 00…`); `test_rel_write_read_record_3` (growTo(3), write record 3, reopen, read back; records 1-2 `FF 00…`); `test_rel_position_past_end_answers_50_then_grows` (RELMStream on the storage: position(5) → 50, write grows to 5).
- [ ] Implement; pass; commit.

### Task 2: links

**Interfaces:** Produces `uint8_t HDDMStream::makeLink(std::string path, std::string target)` (0/26/30/63/72); link following inside `HDDMStream::resolvePath()`/`enterDirectory()`: an LNK entry's sector is read, its PETSCII path converted with `mstr::toUTF8`, resolved from the link's directory (`/` = partition root), depth ≤ 8, else not found. `HDDMFile`: `bool makeLink(std::string target)` for the console; DOS: `LINK:` in `CbmDos::cmdMeatloafExtended` → `MFile` link creation (31 when the cwd is not a `.hdd`); console `ln <target> <name>` in `VFSCommands.cpp`.

- [ ] Tests (fail first): `test_link_to_file_reads_target`; `test_link_to_dir_cd_and_mid_path` (`lnk/file` resolves); `test_link_chain_of_two`; `test_link_loop_is_not_found`; `test_scratch_link_keeps_target` (free count drops by exactly the link sector on create and returns on scratch; target still reads); `test_link_lists_as_lnk`.
- [ ] Implement; pass; build; commit.

### Task 3: new images and partition create/default

**Interfaces:** Produces in a new `struct CfsAdmin` (hdd.h, static functions on an open read/write `MStream*` so tests use `FileContainerStream`): `uint8_t createImage(MStream*, std::string label)`; `uint8_t createPartition(MStream*, std::string name, bool geos, uint32_t sectors /*0 = all free*/, uint8_t* slot_out)`; `uint8_t setDefault(MStream*, uint8_t number)`. `HDDImageRegistry::createImage(url)` / `adminCreate…(url, …)` wrap them with the file open and registry invalidation. DOS: `Ide64Dos::cmdPartitionAdmin` parses `create,<name>[,cfs|geos][,<MB>]`, `default,<n>`; `N0:`/`MD:` of a `.hdd` name route to `HDDImageRegistry::createImage` where `.dhd` routes to `DHDImageRegistry::createImage` (`cbm_dos.cpp:448`, `sd2iec_dos.cpp:180`).

- [ ] Tests (fail first): `test_new_image_is_empty_cfs` (boot id, 0 partitions, backup = last sector); `test_create_partition_grows_image_and_reads_back` (create 2 MB: `$=P` via registry parse lists it, writeFile/readBack inside it); `test_create_in_gap_first_fit`; `test_create_geos_reserves_type_2` (registry lists type 2, not selectable); `test_create_no_size_on_full_image_is_72` (image unchanged); `test_default_sets_dp`.
- [ ] Implement; pass; commit.

### Task 4: delete and pack

**Interfaces:** `uint8_t CfsAdmin::deletePartitions(MStream*, std::vector<uint8_t> numbers)`; `uint8_t CfsAdmin::pack(MStream*, bool* truncate_to /*new size*/)` - moves sectors downward partition by partition (copy then table), rewrites start/end/root/deleted pointers (`+ offset`) and every in-partition pointer? **No**: CFS pointers are absolute LBAs, so moving a partition requires rewriting every pointer inside it - directory, tree and bitmap content. Rule: pack rewrites pointers by walking the partition (directories, trees, links) and adjusting each LBA by the move distance; bitmaps move with the group-relative layout unchanged.

- [ ] Tests (fail first): `test_delete_removes_entry_and_backup`; `test_pack_moves_partition_files_identical` (two partitions with files, delete the first, pack: second's files read back byte-identical, image shorter); `test_pack_leaves_partition_past_image_end`; mutation-check the pointer rewrite.
- [ ] Implement; pass; commit.

### Task 5: hardware and record

- [ ] Build, flash. BASIC REL program on `c64os108.hdd` (create `,L,20`, `P`, write 10, reopen, read 7/3/10, `50` past end). `LINK:` then `LOAD` through it; `CD` through a dir link. `MD:new.hdd`, `partition:create,a,,2`, `partition:create,g,geos,2`, `$=P`, `CP1`, save a file, `partition:delete,1`, `partition:pack`, file in the remaining CFS partition still loads.
- [ ] Findings `docs/superpowers/findings/2026-11-30-cfs-rel-links-partitions-findings.md`; AGENTS.md notes; commit.
