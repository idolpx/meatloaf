# gumbo-query

[Back to summary](README.md)

| | |
| --- | --- |
| Branch | `opt/gumbo-query` |
| Commit | `bf5a8bca` `gumbo-query: pass selector inputs by reference and append matches in place` |
| Component | `components/gumbo-query/` |
| Parent | `8d7c217d` |

## Change

- Take selector, attribute and parser input strings by `const` reference instead of
  copying at each call.
- Make `CQueryUtil::tolower` edit in place.
- Append `unionNodes` matches into the caller's vector instead of copying both vectors
  and the result.
- Stop `nodeExists` copying the node list on every lookup.

Files changed (12): `Document.cpp/.h`, `Node.cpp/.h`, `Parser.cpp/.h`,
`QueryUtil.cpp/.h`, `Selection.cpp/.h`, `Selector.cpp/.h` (+33 / −39).

## Results

Release build, `freenove-esp32-s3-wroom-1`:

| Metric | Before | After | Delta |
| --- | ---: | ---: | ---: |
| Flash | 4,642,453 B | 4,641,657 B | −796 B |
| RAM | 102,884 B | 102,884 B | 0 |

## Verification

`native/test_html_query` passes (6 tests). Hardware not checked. Not flashed to hardware;
C64 not checked.
