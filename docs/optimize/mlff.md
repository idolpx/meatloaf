# mlff

[Back to summary](README.md)

| | |
| --- | --- |
| Branch | `opt/mlff` |
| Commit | `46b65471` `mlff: share NVS setup and trim duplicate printf blocks` |
| Component | `components/mlff/` |
| Parent | `8d7c217d` |

## Change

- Extract the two identical NVS init/open blocks into one shared path.
- Move the file-count summary into `process_files`.
- Merge the partition detail prints into one call with the same output.
- Drop the unused byte counter and fold the duplicate failure path.

Files changed: `components/mlff/mlff.c` (+40 / −70).

## Results

Release build, `freenove-esp32-s3-wroom-1`:

| Metric | Before | After | Delta |
| --- | ---: | ---: | ---: |
| Flash | 4,642,453 B | 4,642,401 B | −52 B |
| RAM | 102,884 B | 102,884 B | 0 |

## Verification

The hardware update path was not checked. Not flashed to hardware; C64 not checked.
