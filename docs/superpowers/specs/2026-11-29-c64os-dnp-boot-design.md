# C64 OS boots from a .dnp and from a DHD partition — design

## Intent

C64 OS should install and boot from `c64os.dnp` (a CMD native-partition image) mounted on
Meatloaf, on the C64 Ultimate, and from the same partition placed inside a `.dhd`. Neither works
today; the plain `.dnp` must work on its own, not only via a DHD.
The suspected cause is Meatloaf's handling of nested subdirectories (`CD`, `/DIR/:file`,
`//OS/...`), which C64 OS uses on every boot (`SYSTEM.T` = `//OS`, `COMPONENTS.T` loads
`R/LIBRARY/:CHARSET.O` etc.).

## Goals

- `C64OS SETUP` runs to completion on the C64U from the `.dnp`, with its questions answered
  for this setup (Meatloaf drive 8, the C64U's hardware).
- C64 OS then boots from the same `.dnp` to its main screen (the App Launcher desktop).
- C64 OS also boots to its main screen from a `.dhd` holding that partition (selected with `CP`).
- A directory listing inside a CMD native subdirectory shows the header the way VICE / a real
  CMD drive does — the subdirectory's own header block (name, id), not the root's
  `"C64 OS" CM 1H`.

## Non-goals

- Applying the 1.01-1.09 updates (the image stays at 1.0.220819).
- DHD packaging as a substitute for fixing the `.dnp` path. The DHD is a second goal, and also
  the VICE oracle for the header check.
- General CMD-DOS conformance work beyond what setup, boot and the header need.

## Anti-goals

- Changing `.dnp` to masquerade as a CMD HD device just because it makes C64 OS happy, without
  evidence that drive identification is the actual cause.
- Changing `MFile::cd()` semantics that the drive relies on for other media (see AGENTS.md:
  `/DIR` descends from the current directory on network paths).
- Writing to the original `~/Downloads/c64/c64os/c64os.dnp`; all work is on a copy.

## Approaches

- **A. Reproduce on hardware, fix each failure at its root (chosen).** Run setup and boot on the
  C64U, read screen + serial, trace each stop to its cause, fix it, with a native test first
  wherever the fix is in `lib/meatloaf`. Fixes only what really breaks; the real loader is the
  final judge.
- B. Native tests of CMD path semantics first, then hardware. Broader, but risks encoding
  guesses about C64 OS, and `lib/device` (where `open()`/`CD` parsing live) has no native
  coverage.
- C. Route `.dnp` to `CmdHdDos`. A guess at the cause; only right if C64 OS keys behaviour off
  drive identification, which A would reveal.

## Decided

- Approach A.
- Subdirectory header: match VICE. Oracle: place the `.dnp` contents as a native partition in a
  `.dhd`, list the same subdirectories with VICE, compare with Meatloaf's listing.
- Setup answers: whatever matches this hardware (C64U, Meatloaf as drive 8, 1351 mouse /
  defaults otherwise); choices made are recorded in the findings.

## Left to the builder

- Order of investigation and the specific fixes, driven by what the hardware shows.
- Which board runs the test (whichever is connected with an SD card), and how the image gets
  to `/sd` (WebDAV or card).
- Recording each defect found, its cause and fix, in AGENTS.md per the project's convention.

## Done when

- Setup completes and C64 OS reaches its main screen from the `.dnp`, captured on screen.
- C64 OS reaches its main screen from the `.dhd` partition, captured on screen.
- Subdirectory listings match VICE's header.
- Each `lib/meatloaf` fix has a native test that fails without it; the native suite shows no new
  failures against its documented baseline.
