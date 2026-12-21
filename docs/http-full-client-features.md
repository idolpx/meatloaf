# Full-Mode HTTP Client — Feature Reference

A guide to using Meatloaf's full-mode HTTP client from Commodore 64 BASIC v2.

## Overview

The full-mode HTTP client lets you make **arbitrary HTTP requests** (GET, POST, PUT) with custom headers and body, and read the response status, headers, and body separately — all from C64 BASIC.

To use it, `OPEN` an HTTP URL with secondary address `2` (read-write mode). This triggers full-mode. Then:

1. Build the request with `PRINT#` commands
2. Send it with `PRINT#1,"s"`
3. Read status, headers, and body with `GET#`

---

## Quick Start — Basic GET

```basic
10 open 1,8,2,"http://example.com/data.json"
20 print#1,"m get"
30 print#1,"s"
40 print#1,"status"
50 get#1,a$:b$=b$+a$:if st=0 then 50
55 print "status: ";b$
60 close 1
```

This fetches `http://example.com/data.json` and prints the HTTP status code (e.g. `200`).

---

## Command Reference

All commands are sent via `PRINT#` to the opened channel. They are **case-insensitive** and dispatched when a `CR` (CHR$(13), the PRINT# line terminator) is received.

| Command | Description | Example |
|---------|-------------|---------|
| `m <method>` | Set the HTTP method | `m get` |
| `h <name>: <value>` | Set a request header | `h content-type: application/json` |
| `h+ <name>: <value>` | Append a request header | `h+ x-custom: first` |
| `b <text>` | Set the request body | `b {"key":"value"}` |
| `b+ <text>` | Append to the request body | `b+ ,"more":"data"` |
| `s` | Send the HTTP request | `s` |
| `status` | Request the HTTP status code | `status` |
| `j <pointer>` | JSON Pointer query on response body | `j /choices/0/message/content` |
| `hq[mod] <selector>` | CSS-selector HTML query on response body | `hq[0]@href ul.stories a` |
| `r-h` | Switch response reading to headers mode | `r-h` |
| `r-b` | Switch response reading to body mode | `r-b` |
| `c` | Clear the request context | `c` |

### `m <method>`
Set the HTTP method.

```basic
print#1,"m get"    : rem GET request (default)
print#1,"m post"   : rem POST request
print#1,"m put"    : rem PUT request
print#1,"m head"   : rem HEAD request
```

### `h <name>: <value>`
Set a request header (replaces any existing value for the same header name).

```basic
print#1,"h content-type: application/json"
print#1,"h authorization: bearer mytoken123"
```

### `h+ <name>: <value>`
Append a request header (allows multiple values for the same header name).

```basic
print#1,"h+ x-custom: first"
print#1,"h+ x-custom: second"
```

### `b <text>`
Set the request body (replaces any existing body).

```basic
print#1,"b ";chr$(123);chr$(34);"key";chr$(34);":";chr$(34);"value";chr$(34);chr$(125)
```

Note: `chr$(34)` produces `"`, `chr$(123)` produces `{`, `chr$(125)` produces `}`. These function calls must be joined with `;` in BASIC v2.

### `b+ <text>`
Append to the request body.

```basic
print#1,"b ";chr$(123);chr$(34);"key";chr$(34);":";chr$(34);"value";chr$(34)
print#1,"b+ ";chr$(44);chr$(34);"nested";chr$(34);":";chr$(123);chr$(34);"a";chr$(34);":1";chr$(125);chr$(125)
```

Produces body: `{"key":"value","nested":{"a":1}}`

### `s`
Send the HTTP request. This executes the actual HTTP call (TCP connect, TLS handshake if HTTPS, body send, response receive). After `s`, the response is buffered and ready to read via `status`/`r-h`/`r-b`.

```basic
print#1,"s"
```

### `status`
Request the HTTP status code. The next `GET#` reads the decimal status (e.g. `200`, `404`, `500`) followed by `CR`.

```basic
print#1,"status"
get#1,a$:rem reads one digit at a time until CR
```

### `j <json-pointer>`
Query the captured JSON response body using an RFC 6901 JSON Pointer, extracting a single value by path. The result is converted to PETSCII and read via `GET#` on the next call.

```basic
print#1,"j /choices/0/message/content"
```

After `j`, call `GET#` to read the extracted value byte by byte until EOI (ST bit 64):

```basic
60 print#1,"j /choices/0/message/content"
70 get#1,a$:if st and 64 then 90
80 print chr$(asc(a$));:goto 70
90 rem done reading json value
```

If the JSON pointer doesn't match or the body isn't valid JSON, ST bit 7 (128) is set on the subsequent `GET#`.

String values are returned **without surrounding quotes** (the original JSON quotes are stripped).

Serialized types:

| JSON type | Output |
|-----------|--------|
| String | Raw bytes, no surrounding quotes |
| Number | Decimal text (e.g. `42`, `3.14`) |
| Boolean | `TRUE` or `FALSE` |
| Null | `NULL` |
| Object | Unformatted PETSCII JSON text |
| Array | Unformatted PETSCII JSON text |

**IMPORTANT — appending the last byte:** When reading the `j` result with `GET#`, the last byte read sets ST bit 64 (EOI) but is also a valid data byte. **Always append the byte to your result string before checking ST**:

```basic
10 rem correct pattern (do not lose last byte)
20 get#ch,a$:b$=b$+a$:if st and 64 then return
```
The status reader helper in this doc uses this pattern. See the SWAPI explorer (`test/http/swapi.bas`) for a complete working example.

### `hq[mod] <css-selector>`
Query the captured HTML response body using CSS selectors (powered by Gumbo HTML5 parser + `gumbo-query`). The result is converted to PETSCII and read via `GET#` on the next call, using the same EOI framing as `j`.

All modifiers are attached directly to `hq` **before the first space**, so everything after the space is passed verbatim as a CSS selector (no escaping needed for `#id`, `.class`, `[attr=val]`, or `:pseudo`):

| Command | Output (PETSCII) | Example |
|---------|------------------|---------|
| `hq <sel>` | Normalized text of match `0` | `hq title` |
| `hq? <sel>` | Match count as decimal digits (`0`, `30`, ...) | `hq? ul.stories a` |
| `hq[<n>] <sel>` | Normalized text of 0-based match `n` | `hq[2] ul.stories a` |
| `hq@<attr> <sel>` | Attribute `<attr>` of match `0` | `hq@content meta[name=description]` |
| `hq[<n>]@<attr> <sel>` | Attribute `<attr>` of match `n` | `hq[2]@href ul.stories a` |
| `hq:<mode> <sel>` | Extractor on match `0` (see modes below) | `hq:own div.price` |
| `hq[<n>]:<mode> <sel>` | Extractor on match `n` | `hq[0]:html p.lead` |
| `hq[*] <sel>` | All matches' normalized text joined by `CR` | `hq[*] ul.menu li` |
| `hq[*]@<attr> <sel>` | All matches' attribute `<attr>` joined by `CR` | `hq[*]@href nav a` |
| `hq[*]:<mode> <sel>` | All matches' extracted values joined by `CR` | `hq[*]:tag #main > *` |

Supported `:<mode>` extractors:

| Mode | Meaning |
|------|---------|
| `text` | All descendant text with whitespace collapsed/trimmed and UTF-8 punctuation normalized (default) |
| `raw` | Un-normalized descendant text (preserves newlines and indentation) |
| `own` | Direct text children only, whitespace collapsed/trimmed |
| `html` | Inner HTML slice from the response body |
| `outer` | Outer HTML slice (for void elements like `<img>`, returns the opening tag) |
| `tag` | Lowercase normalized HTML tag name |

**Text normalization (`text` and `own` modes):** Common UTF-8 typography (`&nbsp;` / `U+00A0`, curly quotes `‘’` `“”`, en/em-dashes `–` `—`, ellipsis `…`, bullet `•`) is mapped to ASCII equivalents and consecutive whitespace/newlines are collapsed to single spaces before PETSCII conversion.

**Caching & performance:** The HTML DOM is parsed lazily on the first `hq` command (in PSRAM on ESP32) and cached for the lifetime of the response, along with the last selector's match list. Calling `hq?`, `hq[0]`, `hq[0]@href`, `hq[1]`, `hq[1]@href` with the same selector in a loop does not re-parse the page or re-run the selector. The cached DOM is freed on `c`, the next `s`, or `CLOSE`.

**Empty matches vs. errors:**
- 0 matches, an out-of-range `[n]`, or a missing attribute returns 0 bytes (immediate EOI, `ST AND 64`), except `hq?` which returns `0`.
- Malformed `hq` modifiers, an invalid CSS selector, or an HTML body exceeding the size cap (512 KB on PSRAM builds, 32 KB on non-PSRAM builds) sets `status` to `-99` and returns a short error message (`HTML query syntax error`, `HTML selector error`, `HTML too large`, `HTML parse error`).

**Build option:** Enabled by default on standard builds; can be compiled out with `-D DISABLE_HTML_QUERY` (also excluded under `MIN_CONFIG` and `MEATLOAF_FS`).

### `r-h`
Switch response reading to headers mode. The next `GET#` calls read response headers, one line at a time. Each header line ends with `CR`. An empty `CR`-only line marks the end of headers.

```basic
print#1,"r-h"
```

### `r-b`
Switch response reading to body mode. The next `GET#` calls read the response body bytes.

```basic
print#1,"r-b"
```

### `c`
Clear the request context (method, headers, body). Use this between requests on the same open channel to start fresh.

```basic
print#1,"c"
```

---

## Reading the Response

The response is read sequentially using `GET#`. After `s`, all response data is buffered. Commands like `status`, `r-h`, and `r-b` control where in the buffer the next read starts from.

### Status Line
```basic
40 print#1,"status"
50 get#1,a$:if st and 64 then 70 : rem EOI
55 if a$=chr$(13) then print:goto 80 : rem CR = end of status
60 print chr$(asc(a$)); : rem print digit
70 goto 50
80 rem status code complete
```

### Headers
```basic
100 print#1,"r-h"
110 get#1,a$:if st and 64 then 130 : rem EOI
120 if a$=chr$(13) then print:goto 140 : rem CR = end of one header
125 print chr$(asc(a$)); : rem print header character
130 goto 110
140 rem end of headers (empty line)
```

### Body

```basic
200 print#1,"r-b"
210 get#1,a$:if st and 64 then 240 : rem EOI = body done
215 if st and 128 then print:print"error" : end
220 print chr$(asc(a$)); : rem print body character
230 goto 210
240 rem body complete
```

**⚠️ Case when reading body bytes (`r-b`):** `asc(a$)` returns the **raw byte** straight
from the HTTP server — no PETSCII conversion happens on the IEC read path.
This applies only to `r-b` (raw body mode). The `j` and `hq` commands DO convert
to PETSCII — see their sections above.

---

## Complete Example — POST with JSON

```basic
10 rem == POST JSON data ==
20 open 1,8,2,"http://httpbin.org/post"
30 print#1,"m post"
40 print#1,"h content-type: application/json"
50 print#1,"h accept: application/json"
60 print#1,"b ";chr$(123);chr$(34);"name";chr$(34);":";chr$(34);"meatloaf";chr$(34);",";chr$(34);"version";chr$(34);":1";chr$(125)
70 print#1,"s"
75 rem == read status ==
80 print#1,"status"
85 b$="":get#1,a$:b$=b$+a$:if st=0 then 85
90 print "status: ";b$
95 rem == read headers ==
100 print#1,"r-h"
105 h$=""
110 get#1,a$:if st and 64 then 130
115 if a$=chr$(13) then print"header: ";h$:h$="":goto 110
120 h$=h$+a$:goto 110
130 print "end of headers"
135 rem == read body ==
140 print#1,"r-b"
145 b$=""
150 get#1,a$:if st and 64 then 170
155 if st and 128 then print"error":end
160 b$=b$+a$:if len(b$)<250 then 150
170 print "body (";len(b$);" bytes)"
175 print left$(b$,200)
180 close 1
```

---

## Complete Example — PUT with body

```basic
10 open 1,8,2,"http://example.com/api/resource"
20 print#1,"m put"
30 print#1,"h content-type: text/plain"
40 print#1,"b this is updated data"
50 print#1,"s"
60 print#1,"status"
70 b$="":get#1,a$:b$=b$+a$:if st=0 then 70
80 print "status: ";b$
90 print#1,"r-b"
100 b$="":get#1,a$:b$=b$+a$:if st=0 then 100
110 print "body: ";left$(b$,200)
120 close 1
```

---

## Multi-Request Cycle

You can make multiple requests on the same open channel by using `c` to clear context between them.

```basic
10 open 1,8,2,"http://example.com/api"
20 rem === first request (POST) ===
30 print#1,"m post"
40 print#1,"b first payload"
50 print#1,"s"
60 print#1,"status"
70 gosub 1000 : rem read status
80 print#1,"r-b"
90 gosub 2000 : rem read body
95 rem === second request (PUT) ===
100 print#1,"c"
110 print#1,"m put"
120 print#1,"b second payload"
130 print#1,"s"
140 print#1,"status"
150 gosub 1000
160 print#1,"r-b"
170 gosub 2000
180 close 1

990 rem helper: read status
1000 b$="":get#1,a$:b$=b$+a$:if st=0 then 1000
1010 print "status: ";b$:return

1990 rem helper: read body (max 250)
2000 b$="":bc=0
2010 get#1,a$:if st and 64 then return
2020 if bc>249 then return
2030 bc=bc+1:b$=b$+a$:goto 2010
```

---

## Error Handling

Errors set the BASIC `ST` variable:

| Bit | Value | Meaning |
|-----|-------|---------|
| 6 | 64 | EOI (end of data) — normal end |
| 7 | 128 | Error occurred |

Check after every `GET#`:

```basic
50 get#1,a$
60 if st and 128 then print"error":end : rem error
70 if st and 64 then print"end of data":end : rem EOI
```

### Status code error map

| HTTP Response | `status` shows | Meaning |
|---------------|----------------|---------|
| 200-299 | e.g. `200` | Success |
| Connection refused | `-1` | Host unreachable |
| DNS failure | `-2` | Host not found |
| 4xx | e.g. `404` | Client error |
| 5xx | e.g. `500` | Server error |

---

## Complete Example — 404 Handling

```basic
10 open 1,8,2,"http://example.com/nonexistent"
20 print#1,"m get"
30 print#1,"s"
40 print#1,"status"
50 b$="":get#1,a$:b$=b$+a$:if st=0 then 50
55 status=val(b$)
60 if status=404 then print"not found!"
70 if status>=400 then print"error ";status:close 1:end
80 rem read body for more details
90 print#1,"r-b"
100 b$="":get#1,a$:b$=b$+a$:if st=0 then 100
110 print"body: ";left$(b$,200)
120 close 1
```

---

## Complete Example — Response Header Mode

```basic
10 open 1,8,2,"http://example.com/echo"
20 print#1,"m get"
30 print#1,"s"
40 print#1,"status"
50 b$="":get#1,a$:b$=b$+a$:if st=0 then 50
55 print "status: ";b$
60 print#1,"r-h"
65 rem read headers one per line
70 get#1,a$:if st and 64 then 90
72 if a$=chr$(13) then print:goto 70 : rem next header
75 print chr$(asc(a$)); : rem print char
80 goto 70
90 print "---end of headers---"
95 print#1,"r-b"
100 get#1,a$:print chr$(asc(a$));:if st=0 then 100
110 close 1
```

---

## Helper Subroutines

Include these in your programs for reusable response reading:

```basic
1000 rem --- read status line into st$ ---
1005 print#ch,"status"
1010 st$=""
1015 get#ch,a$:st$=st$+a$
1020 if st and 64 then return : rem eoi
1025 if st and 128 then return : rem error
1030 if a$=chr$(13) then return : rem cr
1035 goto 1015

2000 rem --- read one header line into r$ ---
2005 print#ch,"r-h"
2010 r$=""
2015 get#ch,a$:r$=r$+a$
2020 if st and 64 then return : rem eoi
2025 if st and 128 then return : rem error
2030 if a$=chr$(13) then return : rem cr = end of this header
2035 goto 2015

3000 rem --- read body into b$ (max 250 bytes) ---
3005 print#ch,"r-b"
3010 b$=""
3015 get#ch,a$
3020 if st and 64 then return : rem eoi — a$ is the final byte
3025 if st and 128 then return : rem error
3030 if len(b$)>249 then return : rem string too long guard
3035 b$=b$+a$
3040 goto 3015
```

Usage with channel 1:

```basic
10 ch=1:open ch,8,2,"http://example.com/data"
20 print#ch,"m get"
30 print#ch,"s":gosub 1000:print"status: ";st$
40 gosub 3000:print"body: ";left$(b$,100)
50 close ch
```

---

## String Search Helper

BASIC v2 has no `INSTR$()` function. Use this to search for substrings:

```basic
900 rem --- search hs$ for nd$, returns in/not-in  ---
905 if len(hs$)=0 or len(nd$)=0 or len(nd$)>len(hs$) then in=0:return
910 for i=1 to len(hs$)-len(nd$)+1
915 if mid$(hs$,i,len(nd$))=nd$ then in=1:return
920 next i
925 in=0:return
```

Usage:

```basic
hs$="hello world":nd$="world":gosub 900
if in then print"found!" : rem prints "found!"
```

---

## String Length Guard

BASIC v2 strings are limited to 255 characters. When reading body data, guard against overflow:

```basic
1000 rem safe body read into b$ (max 250 chars)
1005 b$="":bc=0
1010 get#ch,a$
1015 if st and 64 then return : rem eoi
1020 if bc>249 then return : rem string too long guard
1025 bc=bc+1:b$=b$+a$
1030 goto 1010
```

---

## Test Matrix

The standard test suite (`test/http/http_full_client_test.bas`) exercises all features:

| Test | Feature | What it verifies |
|------|---------|-----------------|
| 1 | Basic GET | Open echo URL, set method, send, read status + headers + body |
| 2 | POST body | Send JSON body, verify echoed response contains "POST" reference |
| 3 | Headers | Set and append custom headers (`h` + `h+`), verify in echoed response |
| 4 | Status code | Read status as decimal text, confirm 200 |
| 5 | Response headers | Use `r-h` to read one header per GET# call |
| 6 | Multi-request | POST then `c` + PUT on same channel, cycle works |
| 7 | 404 handling | Request nonexistent path, confirm 404 status |
| 8 | PUT method | Send PUT with body, verify method echoed |
| 9 | Body append | Use `b+` to build multi-part body |
| 10 | JSON query | JSON Pointer extraction (`j`) on echo server |

---

## Complete Example — JSON Query on POST Response

```basic
10 open 1,8,2,"http://192.168.50.1:11434/v1/chat/completions"
20 print#1,"m post"
30 print#1,"h content-type: application/json"
40 bq$=chr$(123)+chr$(34)+"model"+chr$(34)+":"+chr$(34)+"qwen2.5:0.5b"+chr$(34)
50 bq$=bq$+","+chr$(34)+"messages"+chr$(34)+":[{"+chr$(34)+"role"+chr$(34)+":"+chr$(34)+"user"+chr$(34)
60 bq$=bq$+","+chr$(34)+"content"+chr$(34)+":"+chr$(34)+"hello"+chr$(34)+"}]}"
70 print#1,"b ";bq$
80 print#1,"s"
85 rem query the content field
90 print#1,"j /choices/0/message/content"
95 rem read extracted value
100 get#1,a$:if st and 64 then 120
110 print chr$(asc(a$));:goto 100
120 print:print"---done---"
130 close 1
```

---

## Complete Example — HTML Query (Titles & Links)

```basic
10 open 1,8,2,"http://example.com/"
20 print#1,"m get"
30 print#1,"s"
40 print#1,"status"
50 gosub 500 : if val(r$)<>200 then print "http ";r$:close 1:end
60 print#1,"hq title"
70 gosub 500 : print "title: ";r$
80 print#1,"hq? a[href]"
90 gosub 500 : n=val(r$) : print "links: ";n
100 if n=0 then 160
110 for i=0 to n-1
120 print#1,"hq[";mid$(str$(i),2);"] a[href]"
130 gosub 500 : t$=r$
140 print#1,"hq[";mid$(str$(i),2);"]@href a[href]"
150 gosub 500 : print i;": ";t$;" -> ";r$
155 next i
160 close 1 : end

500 rem --- read query/status value into r$ (appends final EOI byte) ---
510 r$=""
520 get#1,a$
530 if st and 128 then r$="":return
540 if a$<>"" and a$<>chr$(13) then if len(r$)<250 then r$=r$+a$
550 if st and 64 then return
560 if a$=chr$(13) then return
570 goto 520
```

---

## Example Programs

| File | Description |
|------|-------------|
| `test/http/openai_chat_client_json.bas` | OpenAI/Ollama chat from C64 using `j /choices/0/message/content` on the response body |
| `test/http/swapi.bas` | Full SWAPI.dev explorer — browse people, planets, films, species, vehicles, starships with listings, search, and cross-links via JSON Pointer |

---

## Limitations

- **String size**: BASIC v2 strings max out at 255 characters. For larger responses, read in chunks.
- **DELETE method**: Not currently supported by `MeatHttpClient`. Sending `m delete` will fail at dispatch.
- **HTTPS**: Works if Meatloaf firmware has TLS configured (cert bundle attached).
- **Multiple channels**: Each channel supports its own independent request context.
- **Timeout**: HTTP operations have a 10-second default timeout configured in `MeatHttpClient`.
