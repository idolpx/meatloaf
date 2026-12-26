# expat

[Back to summary](README.md)

| | |
| --- | --- |
| Branch | `opt/expat` |
| Commit | `fea9ff1a` `expat: build for size with one generic tokenizer` |
| Component | `components/expat/` |
| Parent | `8d7c217d` |

## Change

The firmware sdkconfig selects `CONFIG_COMPILER_OPTIMIZATION_DEBUG`, so debug and release
builds both compile expat with `-Og`. Compile the expat component target with `-Os` and
define `XML_MIN_SIZE`, expat's size option, in `components/expat/CMakeLists.txt`.

Without `XML_MIN_SIZE`, `xmltok.c` includes `xmltok_impl.c` three times: one 1-byte
tokenizer and separate little-endian and big-endian 2-byte tokenizers. `XML_MIN_SIZE`
keeps one generic tokenizer for all encodings and classifies bytes through the encoding's
function table. All encodings (UTF-8, UTF-16, ISO-8859-1, US-ASCII) stay available and
parse the same documents the same way. XML parsing is slower because byte classification
is a call per byte.

Files changed: `components/expat/CMakeLists.txt` (+8).

## Results

Release build, `freenove-esp32-s3-wroom-1`:

| Metric | Before | After | Delta |
| --- | ---: | ---: | ---: |
| Flash | 4,642,261 B | 4,615,385 B | −26,876 B |
| RAM | 102,884 B | 102,884 B | 0 |

- `.flash.text` 3,499,102 → 3,472,602 B (−26,500 B); `.flash.rodata` 965,636 → 965,260 B
  (−376 B); `.xt.lit` −432 B; `.xt.prop` −648 B.
- `.iram0.text` 120,819 B unchanged.
- Expat symbols in the ELF: 77,950 → 50,270 B (−27,680 B). 90 expat symbols are removed
  (28,657 B): 57 `little2_`/`big2_`/`unicode_byte_type` functions (22,150 B) and 33 other
  expat helpers (6,507 B). 18 new symbols total 1,159 B (encoding-classification wrappers
  and `-Os` splits).
- Link-order drift on the clean build: non-expat symbols moved +1,843 B in total (+1,925 B
  in gumbo, −82 B elsewhere), plus −1,039 B of unnamed literal-pool and alignment bytes.
  Accounting: −27,680 + 1,843 − 1,039 = −26,876 B.

## Verification

- Host differential test: old and new expat produce identical callback traces, errors and
  positions for 22 test documents (UTF-8, UTF-16LE/BE with and without BOM, ISO-8859-1,
  US-ASCII, WebDAV and XAR samples, internal DTD subset, malformed XML) at four chunk
  sizes, and for 600 random and fuzzed inputs at four chunk sizes.
- Parsing a 1.6 MB WebDAV response on the host took about 1.4× the old time.
- `compile_commands.json` lists `-Os` and `-DXML_MIN_SIZE` for all five expat sources; the
  saved opt ELF's DWARF producer for `xmlparse.c` shows `-Og -Os`, so `-Os` wins. Build is
  clean (no new warnings).
- Not flashed to hardware; C64 not checked.
