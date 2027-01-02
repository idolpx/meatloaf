# AI:// Filesystem Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Let a C64 program hold a conversation with an OpenAI-compatible server through `OPEN 2,8,2,"AI://"`, `PRINT#` and `GET#`.

**Architecture:** Pure parts (provider settings, conversation, event stream, text conversion) and `AIMStream` have no ESP-IDF dependency and are tested natively over a fake `AITransport`. `AIMSession` implements that transport with `esp_http_client`. Files mirror `lib/meatloaf/network/ws.*` and `ws/`.

**Tech Stack:** C++17, ESP-IDF through PlatformIO, `esp_http_client`, nlohmann (`psram_json`), Unity native tests, C64 BASIC V2.

**Spec:** `docs/superpowers/specs/2026-12-31-ai-filesystem-and-secrets-design.md`, Parts 2 and 3. Needs `2026-12-31-secrets-folder.md` done first.

## Global Constraints

- Every `.cpp` and `.h` of the feature is wrapped whole in `#if !defined(DISABLE_AI) && !defined(MIN_CONFIG) // MEATLOAF-GATE`.
- Key: only sent to the origin (scheme, host, port) it was stored under; redirects are not followed; never logged or printed.
- Limits: question 4096 bytes; history 16384 bytes; remembered part of an answer 8192 bytes; connect 10 s; first visible text 60 s; between visible text 30 s.
- Default provider `openai`, URL `https://api.openai.com/v1/chat/completions`, model `gpt-5.4-nano`.
- Default instructions, verbatim: `Answer in plain text without Markdown. Be brief, the reader has a 40 column screen.`
- Request fields: `model`, `messages`, `stream` only.
- `-fno-exceptions`: `psram_json::parse(text, nullptr, false)`, `json_str()`, never `value()`; dump with `error_handler_t::replace`.
- GPL header on new source files; none under `test/`. Commits, code and docs name no AI tool as author.
- Native run: `pio test -e native -f native/test_ai`.

## Review Focus

1. A server that sends events without text for minutes (keep-alives, reasoning): the read ends at the limit with `?no answer`. (Task 4)
2. An answer cut in the middle of a multi-byte character or a CRLF: the C64 sees one right character, one CR. (Task 3)
3. The kept connection was closed by the server while the user typed: the next question works. (Task 5)
4. A chunk that exactly fills the caller's buffer: no false end of answer. (Task 4)
5. `config.json` with wrong types under `ai`: built-in defaults, no reboot. (Task 1)

---

### Task 1: Providers and the `ai` console command

**Files:**
- Create: `lib/meatloaf/network/ai/ai_provider.h`, `ai_provider.cpp`; `lib/console/Commands/AICommands.h`, `AICommands.cpp`
- Modify: `lib/console/Console.cpp` (`registerNetworkCommands()`), `platformio.ini.sample` (a commented `;-D DISABLE_AI` beside `DISABLE_CAST`)
- Test: `test/native/test_ai/engine_sources.cpp`, `test/native/test_ai/test_ai.cpp`

**Interfaces:**
- Consumes: `secrets()` from the first plan.
- Produces:

```cpp
struct AIProvider { std::string name, url, model, system; };
std::string aiDefaultName(const psram_json &root);                              // "openai" when unset
bool aiFindProvider(const psram_json &root, const std::string &name, AIProvider &out); // "" = default
std::vector<std::string> aiProviderNames(const psram_json &root);               // openai always included
std::string aiOrigin(const std::string &url);  // "https://api.openai.com"; "" when not usable
std::string aiNameFromUrl(const std::string &url); // "AI://Ollama/" -> "ollama"
```

- [ ] **Step 1: Write the failing tests.**
  - Empty root: default is `openai` with the built-in url, model and instructions; an unknown name returns false.
  - A partial `openai` entry overrides only the given fields; a new provider without a url returns false, without `system` gets the default instructions.
  - `ai`, `providers`, an entry or a field of the wrong type: treated as absent.
  - `aiOrigin`: `https://API.OpenAI.com/v1/x` and `https://api.openai.com:443/v1` both give `https://api.openai.com`; `http://192.168.1.20:11434/v1` gives `http://192.168.1.20:11434`; `https://api.openai.com@evil.test/v1`, `ftp://x/`, `https:///x` and `""` give `""`.
  - `aiNameFromUrl`: `ai://` gives `""`, `AI://OLLAMA` and `ai://ollama/` give `ollama`.
- [ ] **Step 2:** Run the suite. Expected: build fails. **Step 3:** Implement. **Step 4:** Run. Expected: PASS.
- [ ] **Step 5: Console command** `ai`, exactly the forms in the spec: no argument lists `name  url  model  key set|no key` with `*` on the default; `key <name> [key]`; `set <name> url|model|system <text...>` (words joined by one space); `default <name>`. `set url` refuses a url whose `aiOrigin()` is empty. `key` uses `secrets().set/remove("ai", origin)` and warns for `http://`. Settings go through `mlConfig.data()` and `mlConfig.save()`. Usage text on anything else.
- [ ] **Step 6:** Build `lolin-d32-pro`, commit: `ai: add provider settings and the ai console command`.

### Task 2: Conversation and request

**Files:**
- Create: `lib/meatloaf/network/ai/ai_chat.h`, `ai_chat.cpp`
- Test: `test/native/test_ai/test_ai.cpp`

**Interfaces:**
- Produces:

```cpp
class AIConversation {
public:
    AIConversation(std::string model, std::string system);
    void setModel(const std::string &m);
    void setSystem(const std::string &s);      // empty restores the one given to the constructor
    std::string request(const std::string &question) const;       // the JSON body
    void add(const std::string &question, const std::string &answer); // trims to the limits
    void clear();
};
// One event line or whole reply at a time.
class AIEvents {
public:
    void feed(const std::string &bytes);
    bool next(std::string &text);              // visible text, possibly empty; false = need more bytes
    bool done() const;                         // [DONE] seen
    std::string error() const;                 // error.message inside the stream, else ""
};
std::string aiPlainReply(const std::string &json);  // choices[0].message.content, else ""
std::string aiErrorText(int status, const std::string &body, const std::string &provider);
```

- [ ] **Step 1: Write the failing tests.**
  - `request`: parsed back, `messages` is system, then history in order, then the question; `stream` is true; exactly three fields. A question with `"`, `\`, a tab, `é` and the invalid byte `0xFF` gives valid JSON.
  - `add`: past 16384 bytes the oldest pair goes and the first message stays system; a 20000-byte answer is kept as its first 8192 bytes, cut on a character boundary.
  - `AIEvents`: a recorded stream with a role-only event, three text events, a `: keep-alive` comment, `finish_reason` and `data: [DONE]`, with LF and with CRLF, **fed split at every byte position**, always gives the same text. `reasoning_content` gives no text. `data:{...}` without a space works. A damaged event is skipped. An `error` object ends up in `error()`. A line over 64 KB is dropped, not collected.
  - `aiErrorText`: 401 and 403 give `?key refused`, 429 gives `?no credit or too many requests`, others give `?` plus `error.message` on one line of at most 200 bytes, or `?server error <status>` without one.
- [ ] **Step 2:** Run. Expected: FAIL. **Step 3:** Implement. **Step 4:** Run. Expected: PASS.
- [ ] **Step 5:** Commit: `ai: add the conversation and the event stream parser`.

### Task 3: Text for the C64

**Files:**
- Create: `lib/meatloaf/network/ai/ai_text.h`, `ai_text.cpp`
- Test: `test/native/test_ai/test_ai.cpp`

**Interfaces:**
- Produces: `class AITextOut { std::string feed(const std::string &utf8); std::string finish(); };` returns PETSCII and keeps an incomplete character or a lone CR until the next call.

- [ ] **Step 1: Write the failing tests.** `Hello` equals `mstr::toPETSCII2("Hello")`; LF, CR and CRLF each give one `$0D`; `“a”` gives `"a"`; `’` gives `'`; en and em dash give `-`; `…` gives `...`; `•` gives `*`; a no-break space gives a space; `é` and an emoji each give one `?`; a zero-width joiner or variation selector gives nothing; the same text split at every byte gives the same result; `finish()` after half a character gives one `?`; printable ASCII never gives an empty result.
- [ ] **Step 2:** Run. Expected: FAIL. **Step 3:** Implement: replace first, then `mstr::toPETSCII2()`. **Step 4:** Run. Expected: PASS.
- [ ] **Step 5:** Commit: `ai: convert answers to PETSCII`.

### Task 4: AIMStream

**Files:**
- Create: `lib/meatloaf/network/ai/ai_stream.h`, `ai_stream.cpp`
- Test: `test/native/test_ai/test_ai_stream.cpp`

**Interfaces:**
- Consumes: Tasks 2 and 3.
- Produces:

```cpp
class AITransport {
public:
    enum class Rx { Data, Timeout, End, Lost };
    static constexpr int NO_CONNECTION = 0, TIMED_OUT = -1, NO_KEY = -2;
    virtual ~AITransport() = default;
    virtual int start(const std::string &body, uint32_t timeout_ms) = 0; // HTTP status or one above
    virtual bool eventStream() = 0;                                      // reply is text/event-stream
    virtual Rx read(std::string &bytes, uint32_t timeout_ms) = 0;
    virtual void stop() = 0;       // give up the running answer
    virtual void close() = 0;      // disconnect, release the broker hold
    virtual uint32_t nowMs() = 0;
};
class AIMStream : public MStream {
public:
    AIMStream(std::string url, std::shared_ptr<AITransport> t, const AIProvider &p);
};
```

  Overrides as `WSMStream` in `ws/ws_stream.h`, except that `discardsReadAheadOnWrite()` keeps its default (true) and `eos()` is true only when an answer has ended and was handed over.

- [ ] **Step 1: Write the failing tests** with a fake transport that has a script and its own clock. A helper `fill()` imitates the channel: 512 bytes, `read()` until it returns 0.
  - `test_question_and_answer`: write `hi\r`; nothing is started; the first `fill()` starts one request and returns the first piece alone; later fills return the rest; then a fill of 0 bytes. Another question then works, and its request holds the first pair.
  - `test_question_in_pieces`: three writes make one question. Empty line: ignored. 4097 bytes: `?question too long`, code 3, nothing started.
  - `test_exact_fill`: a piece of exactly 512 bytes, then more: no fill in between starts with 0.
  - `test_silent_model`: events without text every second: `?no answer`, code 2, at 60 s for the first text and 30 s after some.
  - `test_errors`: `NO_CONNECTION` gives `?cannot connect` (1), `TIMED_OUT` gives `?no answer` (2), `NO_KEY` gives `?no key for openai` (3), 401 gives `?key refused` (401). After each, the next request does not contain the failed question.
  - `test_lost_midway`: text, then `Lost`: text, CR, `?connection lost`; the history holds the text without the note.
  - `test_new_question_interrupts`: unread rest is dropped, `stop()` is called, the part received is in the history.
  - `test_second_question_replaces_first`, and the same with a command in place of the second: the first is never sent.
  - `test_commands`: `/new`, `/model x`, `/system y`, `/system`, `/status`, `/NEW` answer as in the spec and show in the next request; `/status` before any question is `0,"ok"`; `/what` gives `?unknown command`; `//x` asks `/x`.
  - `test_plain_json_reply`; `test_empty_answer` gives `?no answer`; `test_open_needs_read_and_write`; `test_close_stops_and_releases` calls `stop()` and `close()` once.
- [ ] **Step 2:** Run. Expected: FAIL.
- [ ] **Step 3: Implement** as a state machine: Idle, Pending, Streaming, Reply (text ready, then end), Ended. The 0 owed after a piece follows `WSMStream::read()`, including its rule for a piece that ends exactly at `size`. Answers in progress keep only the first 8192 bytes for the history.
- [ ] **Step 4:** Run. Expected: PASS.
- [ ] **Step 5:** Commit: `ai: add the chat stream`.

### Task 5: AIMSession, AIMFile, AIMFileSystem

**Files:**
- Create: `lib/meatloaf/network/ai.h`, `ai.cpp`
- Modify: `lib/meatloaf/meatloaf.cpp` (include, instance and list entry beside `wsFS`, under `#ifndef DISABLE_AI`)
- Check: `test/native/test_ai/host/fake_ai_server.py`

**Interfaces:**
- Consumes: `AITransport`, `aiFindProvider`, `aiOrigin`, `secrets()`.
- Produces: `AIMSession : public MSession, public AITransport` (scheme `ai`, key `ai://<name>#<serial>`, `keep_alive_interval = 0`, held while the stream is open); `AIMFile : public MFile`; `AIMFileSystem : public MFileSystem` (`handles()` for `ai://`, any case).

- [ ] **Step 1: Session.** One `esp_http_client` handle, `esp_crt_bundle_attach`, `disable_auto_redirect = true`, POST, headers `Content-Type: application/json`, `Accept: text/event-stream`, and `Authorization: Bearer <key>` when a key is stored for `aiOrigin(url)`. No key: `NO_KEY` when the origin is `https://api.openai.com`, otherwise send without one (local servers need none). `SecretRead::Error` counts as no key. A mutex guards the handle, as in `WSMSession`.
- [ ] **Step 2: Connection reuse.** After a fully read answer, keep the connection. When a reused connection fails before any reply byte, reconnect once within the same time limit. `stop()` on an unfinished answer closes it.
- [ ] **Step 3: File and filesystem** as in `ws.h`. `getSourceStream()` returns null for an unknown provider or a mode without both `in` and `out`.
- [ ] **Step 4: `fake_ai_server.py`** (standard library): streams words with a delay; the question selects a case: `slow`, `401`, `429`, `drop`, `plain`, `redirect`, `utf8`, and `closeafter` (ends the connection after the answer). It prints whether an `Authorization` header came, never its value.
- [ ] **Step 5: Check on the console** of the emulator or a board: `ai set fake url http://<host>:8080/v1/chat/completions`, `ai set fake model x`, `use 8`, `open 2 ai://fake`, `write 2 hello 0x0D`, `read 2`; then each case. `redirect` must not reach the second address. After `closeafter` the next question works. `close 2`, wait 60 s: the session is gone and free internal memory is back.
- [ ] **Step 6:** Build `fujiloaf-rev0`, `lolin-d32-pro`, `esp32-s3-devkitc-1`, and one of them with `-D DISABLE_AI`. A board that overflows gets `DISABLE_AI` in the sample with a dated comment. Record the sizes.
- [ ] **Step 7:** Commit: `ai: add the ai:// filesystem`.

### Task 6: Sample program and documentation

**Files:**
- Create: `apps/ai/chat.bas`, `apps/ai/README.md`, `docs/ai.md`
- Modify: `README.md` (one line in the protocol list), `lib/meatloaf/AGENTS.md`, `AGENTS.md` (durable rules only)

- [ ] **Step 1:** Consult the skills `commodore64-basic` and `commodore64-networking`, then write `chat.bas`: device number in a variable at the top, the input routine of `apps/cast/castcmd.bas:3000`, word wrap at 40 columns that also handles words over 40 characters and CRs in the answer, `q` quits, `/` lines passed on, no answer within the open handled by reading `ST` and channel 15.
- [ ] **Step 2:** Tokenize it with `petcat` or `bc64` and run it in VICE with the channel I/O replaced by a canned answer, to check wrapping and input. Skip only if neither tool can be installed, and say so.
- [ ] **Step 3:** Write the docs: setup, the program's commands, local servers (Ollama), limits, costs (earlier text is sent again), the 60 s wait that blocks other drives.
- [ ] **Step 4:** Run the whole native suite once and compare failures with `main`.
- [ ] **Step 5:** Commit: `ai: add the chat sample and documentation`. Open the pull request.
- [ ] **Step 6: On a real C64 (Jaime):** the sample against OpenAI and a local server. This also confirms that `gpt-5.4-nano` accepts this endpoint; if it does not, change the default model before merging.
