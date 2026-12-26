# ps2

[Back to summary](README.md)

| | |
| --- | --- |
| Branch | `opt/ps2` |
| Commit | `36b69e36` `ps2: table-drive ASCII typing and share mouse helpers` |
| Component | `components/ps2/` |
| Parent | `8d7c217d` |

## Change

- Replace the 95-case character switch in `PS2Keyboard::type(const char*)` with a
  95-entry lookup table generated from the old mapping and verified row by row. The
  function shrinks from 1,812 B to 191 B, plus a 190 B table.
- Share the mouse NVS save/load logging helpers.
- Build the NVS namespace in a buffer instead of `std::string` concatenation.
- Share the mouse press/release button switch and replace the scale switch with a table.

Files changed: `components/ps2/src/ps2_keyboard.cpp`,
`components/ps2/src/ps2_mouse.cpp`, `components/ps2/src/ps2_mouse.h`
(+158 / −423).

## Results

Release build, `freenove-esp32-s3-wroom-1`:

| Metric | Before | After | Delta |
| --- | ---: | ---: | ---: |
| Flash | 4,642,453 B | 4,641,197 B | −1,256 B |
| RAM | 102,884 B | 102,884 B | 0 |

The lookup table adds about 190 B to `.flash.rodata`; the text reduction is larger than
that.

## Verification

PS/2 keyboard and mouse hardware not checked. Not flashed to hardware; C64 not checked.
