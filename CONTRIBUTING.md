# Contributing to Meatloaf

Thanks for helping. This page covers how to build, test and send a change. The rules for the code
itself, and the reasons behind them, are in [`AGENTS.md`](AGENTS.md). It is written for people as well
as for coding assistants, and where the two files differ, `AGENTS.md` wins.

## Ask or report

- Questions and ideas: [Discord](https://discord.gg/FwJUe8kQpS), or a
  [GitHub issue](https://github.com/idolpx/meatloaf/issues).
- Bugs: open an issue with the board, the firmware version, the computer and its ROM (stock or
  JiffyDOS), the exact command or program that fails, and the serial log if you can get one.
- Before you start on something large, such as a new device, a new protocol or a rework of shared
  code, describe it first. Also look at the open pull requests and branches, because someone may
  already be working on it.

## Set up and build

Meatloaf builds with [PlatformIO](https://platformio.org/). Use its VS Code extension, or install the
`pio` command line tool with `pip install platformio`. The first build downloads the ESP-IDF
toolchain and takes a while.

1. Get the code and make your own settings file:

   ```sh
   git clone https://github.com/idolpx/meatloaf.git
   cd meatloaf
   cp platformio.ini.sample platformio.ini
   ```

2. In `platformio.ini`, remove the `;` in front of the one `environment = ...` line that matches your
   board. If PlatformIO doesn't find your board's port, also set `upload_port` and `monitor_port` in
   the `[env]` section.

3. Build and upload. The filesystem holds the web app and the default settings, and has to be
   uploaded once before the first firmware:

   ```sh
   pio run                          # build the firmware
   pio run -t uploadfs              # upload the filesystem, once
   pio run -t upload -t monitor     # build, upload the firmware and open the serial monitor
   ```

These commands use the board set in `platformio.ini`. Add `-e` to choose another one, and `-t clean`
to start over:

```sh
pio run -e esp32-s3-devkitc-1                      # build for another board
pio run -e esp32-s3-devkitc-1 -t upload            # build and upload to it
pio run -e lolin-d32-pro -e esp32-s3-devkitc-1     # build for two boards
pio run -t clean                                   # delete the build output
pio device monitor                                 # only open the serial monitor
```

[Building the firmware](docs/building-firmware.md) has the VS Code steps and the feature switches.

After you add or remove a source file, delete `.pio/build/<environment>/CMakeCache.txt`. A new
directory under `lib/` must also be added to the include and source lists in `src/CMakeLists.txt`.

## Where things are

| Path | What it holds |
|---|---|
| `src/main.cpp` | Start-up |
| `lib/bus/` | Bus protocols and timing; the fast loaders are in `lib/bus/iec/` |
| `lib/device/iec/` | The drives, printer, clock, network and other devices on the IEC bus |
| `lib/meatloaf/` | Streams and file systems: disk images, archives, network protocols |
| `lib/console/`, `lib/www/` | The console, and the web and WebDAV server |
| `include/pinmap/` | One pin map per board |
| `components/` | Mostly third-party libraries |
| `test/native/`, `test/hardware/` | Tests that run on your computer, and scripts that test a real board |

To add a file system, read [docs/filesystems.md](docs/filesystems.md) and
[lib/meatloaf/AGENTS.md](lib/meatloaf/AGENTS.md). To add a board, see "Adding Support for a New Board"
in `AGENTS.md`.

## Test your change

The repository has no automatic checks on pull requests, so what you run yourself is all the testing
a change gets.

1. **Run the native tests for the code you touched.** They need no hardware, but they do need an
   environment set in `platformio.ini`, even if it is `native`.

   ```sh
   pio test -e native -f native/test_dos_parse    # one suite
   pio test -e native                             # all of them
   ```

   - Some suites fail on a clean checkout, depending on your compiler and system. Run the same suite
     on `main` before you look for the fault in your change.
   - Look at the number of skipped tests. The disk image tests need VICE's `c1541` (set `C1541` if it
     is not on your `PATH`), and others need sample files that are not in the repository. Without
     them the tests are skipped, and the run still says it passed.
   - `test_cast` and `test_cast_hap` need the ESP-IDF package, which PlatformIO installs the first
     time you build for an ESP32 board.
2. **Add a test when you fix a bug**, if the code can run on a computer. It should fail without your
   fix. Code in `lib/meatloaf` must not include device headers, except behind `#ifndef TEST_NATIVE`,
   or the native tests stop building.
3. **Build the firmware** for your board. If you changed shared code, build one ESP32 board (such as
   `lolin-d32-pro`) and one ESP32-S3 board (such as `esp32-s3-devkitc-1`). The plain ESP32 boards are
   almost out of room, so a change can link on an S3 and fail there.

   ```sh
   pio run -e lolin-d32-pro -e esp32-s3-devkitc-1
   ```
4. **Try it on hardware** if it touches the bus, a fast loader, the network or the SD card. If you
   can't, say so in the pull request.

## Write the code

- **Change only what the change needs.** Match the style of the file you are in. Don't reformat, tidy
  or refactor code nearby; mention what you found instead.
- **Keep it simple.** Write the least code that solves the problem, with no options or abstractions
  that nobody asked for.
- **Start each new source file with the license block** from `AGENTS.md`, with the current year. Test
  files and generated files don't need it. Files that come from another project keep the header
  they came with.
- **Exceptions are off.** Anything that throws restarts the device, including `std::stoi()`. Use
  `strtol()` on input, check allocations, and read settings with `json_int()` and `json_str()`.
- **Internal memory is scarce, and task stacks can only use internal memory.** Put large buffers on
  the heap, in PSRAM where there is any, and never on the stack. Fall back to normal memory on boards
  without PSRAM.
- **Bus timing is critical.** Don't log, allocate or read flash in a timed loop or with interrupts
  off. Use `Debug_printv()` for logging, not `console.printf()`, in code that does network I/O.
- **Large optional features** need a `DISABLE_...` switch, so small boards can leave them out. List it
  in `platformio.ini.sample` and in [the feature gates](docs/building-firmware.md#feature-gates).

### Code style

These rules apply to the lines you write. Older code often looks different: leave it as it is, and when
a file clearly has its own style, follow the file.

**Layout**

- Indent with 4 spaces, never tabs. Put each opening brace on its own line. Keep lines to about 95
  characters.
- Don't sort or reorder includes, and don't run a formatter over a whole file.

**Names**

- Name things for what they hold, in at least three letters, loop counters included: `idx` or `track`,
  not `i` or `t`. One-letter names can't be searched for.
- Keep an acronym in one case: `httpClient` or `HTTPClient`, not `HttpClient`.
- Start private members of a new class with `_`. In an existing class, use the form it already has,
  such as `m_name` in the bus code.

**C++**

- Use `std::string`, not Arduino's `String`. Use `nullptr`, not `NULL`, and `static_cast` or
  `reinterpret_cast` instead of C-style casts.
- Use an `enum class` for a set of modes, types or commands, not a list of `#define`s.
- Give every member a starting value. Mark overriding functions `override`, and give base classes a
  virtual destructor.
- Let an object own each resource: a `std::unique_ptr`, a container or a small wrapper, not a `new`
  with a `delete` further down. Check that nothing leaks when a function returns early.
- Check lengths before you copy into a buffer. Use `snprintf()`, never `sprintf()`, `strcpy()` or
  `strcat()`.
- For numbers in a file or network format, use the types that fix the byte order, such as `u16le_t` and
  `u32be_t` from `include/global_types.h`, instead of shifting bytes by hand.
- For a new function that reports success or failure, return `success_is_true` or `error_is_true` from
  `include/global_types.h` instead of `bool`, and test it with `.is_success()` or `.is_error()`. Keep
  `bool` where you override a function that returns it, such as `MStream::open()`.

  ```cpp
  success_is_true loadIndex(const std::string &path);

  if (loadIndex(path).is_error())
  {
      Debug_printv("cannot read index [%s]", path.c_str());
      RETURN_ERROR_AS_FALSE();
  }
  ```

**Structure**

- Give a class one job, and keep functions short enough to read on one screen. Return early on an error
  instead of nesting the rest inside an `if`.
- Add a new format, protocol or device as its own class that overrides the shared one. Don't copy an
  implementation, and don't add a special case to the shared code.
- Don't add global state or a new singleton. Keep state in the object that owns it, such as the device,
  the bus or the web server.
- Don't branch on the platform or the board. Under `lib/`, don't add an `#if` on a platform macro
  (`BUILD_...`), a board macro (`PINMAP_...`) or a feature that only some boards turn on, such as
  `ENABLE_DISPLAY`. If your change touches one that is already there, remove it. Put the difference in a
  subclass that overrides a virtual function, with a base class whose functions do nothing for the
  boards without the feature, and let `src/main.cpp` choose which one to use. Under `lib/`, such an
  `#if` only belongs:
  - in the headers that choose the bus and its devices: `lib/bus/bus.h`, `lib/media/media.h` and the
    ones directly in `lib/device/`, such as `device.h` and `disk.h`
  - around a whole file that is only for one platform or feature
  - where a feature is registered: the file systems in `lib/meatloaf/meatloaf.cpp` and the commands in
    `lib/console/Console.cpp`
- When boards differ in their hardware, define what the board can do in its pin map in
  `include/pinmap/`, and test for that in one place, as `lib/display/lcd.h` does with `PIN_TFT_MOSI`.

**Comments**

- Keep comments short, and say why, not what: a timing limit, a hardware quirk, a protocol rule.
- Don't describe your edit in a comment ("added to fix..."). That belongs in the commit message.
- Don't leave commented-out code behind. Read the comments near your change again, and fix any that are
  no longer true.

### Keep the notes right

`AGENTS.md` has a long list of "Important Notes", each one a problem somebody already had to debug.
Search it for the area you are changing. If your change makes a note wrong, fix the note in the same
pull request. Do the same for `README.md` and `docs/` when you change what users see.

## Files to leave out of a commit

- `platformio.ini`, which holds your board choice and WiFi password. A setting that everyone needs
  goes in `platformio.ini.sample`.
- `sdkconfig.*` and `include/version.h`, unless you mean to change them. Git tracks them although
  `.gitignore` lists them, and a build can rewrite them. A new board's `sdkconfig` file needs
  `git add -f`.
- Your own WiFi password, tokens or server addresses in `data/`.
- Build output, logs and other temporary files.

Check `git status` and `git diff --stat` before you commit.

## Send a pull request

1. Fork the repository, make a branch from the latest `main`, and open the pull request against
   `main`.
2. Keep each pull request to one fix or one feature, and put a refactor or a rename in its own. Several
   small ones are easier to review than one large one.
3. Give it a short title that says what changes, as an instruction: "Add foo", not "Added foo". A
   prefix for the area is welcome, such as `fix(d64): ...` or `WebDAV: ...`.
4. In the description, say what was wrong or missing, what changes for the user, and how you tested
   it: which suites, which board, which computer. Also say what you did not test.
5. Write `Fixes #123` if it closes an issue.
6. Don't name AI tools or their vendors in code, comments, commit messages, branch names or pull
   requests. Remove the `Co-Authored-By` and "Generated with" lines that some assistants add. You are
   responsible for the change, whatever you wrote it with.

## License

Meatloaf is licensed under the [GNU GPL v3](LICENSE), and contributions are accepted under the same
license.
