# Development Guide

This guide covers setting up a development checkout, building, testing,
code-quality checks, documentation generation and the repository layout.

## Prerequisites

- CMake >= 4.0 and Ninja
- C++20 compiler (GCC, Clang or MSVC)
- Conan 2 (used to install FFmpeg, SQLite, spdlog, etc. and generate toolchains)
- `just` command runner
- `sccache` (configured as the compiler launcher in the CMake presets)
- FFmpeg development libraries (`libavformat`, `libavcodec`, `libswresample`,
  `libavutil`)
- SQLite3 with FTS5 and zlib (provided directly and/or via Conan)
- Optional: Doxygen + Graphviz (`dot`) for HTML docs
- Optional: clang-format 19, clang-tidy, cppcheck for quality checks
- Optional: Flutter SDK 3.50+ for `reader_ui/` (in this environment:
  `/home/alex/development/flutter`). `just gui` builds `reader_capi` and runs
  the Flutter Linux desktop app; use `just gui-test` for Flutter tests and
  `just gui-build` for the Linux bundle.

Submodules `external/whisper.cpp` and `external/sqlite_modern_cpp` are required.

## Fresh checkout bootstrap

```bash
git submodule update --init --recursive
conan profile detect --force
just conan-debug          # default/conan Debug dependencies
```

`CMakePresets.json` points every preset at
`build/conan/<preset>/conan_toolchain.cmake`, so install Conan dependencies
before configuring any preset. Use `just conan-release` (or
`just test-release`, which runs it) for Release presets.

Run a normal build and the test suite:

```bash
just build                # debug libraries -> build/debug/tools/reader_demo
just test                 # configure/build preset "tests", then ctest
just demo                 # build and run the CLI demo (alias: just run)
just gui                  # build reader_capi and run the Flutter desktop app
```

Always prefer the `just` recipes over invoking `cmake -S . -B build` directly;
the presets provide the Conan toolchains and per-preset build directories.

## Build presets and recipes

| Preset / recipe | Build directory | Purpose |
| --- | --- | --- |
| `debug` / `just build` | `build/debug` | Debug app/library |
| `release` / `just build-release` | `build/release` | Release build |
| `relwithdebinfo`, `minsizerel` | `build/<preset>` | Alternative optimization modes |
| `tests` / `just test` | `build/tests` | Debug libraries, tests and `libreader_capi` |
| `tests-release` / `just test-release` | `build/tests-release` | Release tests (runs `conan-release`) |
| `docs` / `just doc` | `build/docs` | Doxygen HTML in `build/docs/html` |
| `full` / `just build-full` | `build/full` | Debug + tests + docs |
| `asan`, `ubsan`, `tsan`, `msan`, `asan-ubsan` | `build/<preset>` | Build + run tests under sanitizers |
| `coverage` / `just coverage` | `build/coverage` | GCC coverage workflow and HTML report |

`just --list` shows all recipes. Useful ones include `just rebuild`,
`just demo-release`, `just gui-test`, `just gui-build`, `just clean`,
`just cache-stats`, `just cache-clear`.

### Running a single test

GoogleTest targets are registered with `gtest_discover_tests`:

```bash
./build/tests/tests/Audio/AudioTests --gtest_filter='DecoderBasicTests.*'
ctest --preset tests -R 'SyncTests'
```

Test executables: `AudioTests`, `TranscriberTests` (uses a mock Whisper
implementation), `StorageTests`, `TextTests`, `SyncTests`, `AppTests` and
`CapiTests`. Tests generate audio and temporary databases in temp directories;
no model file or fixture media is required. See
<a href="../tests/README.md">tests/README.md</a>.

## Code quality

```bash
just format          # clang-format 19 over src include tests
just check-format    # verify formatting without editing
just lint            # clang-tidy on project sources (build/tests compile DB)
just lint src/App/BookSession.cpp   # clang-tidy specific files
just fix             # apply clang-tidy fixes then format
just cppcheck        # cppcheck over src, include, tests
just quality         # check-format + lint + cppcheck
just verify          # test + quality
```

Configuration files: `.clang-format` (LLVM style, 4-space indents, 100 columns),
`.clang-tidy` (bugprone/performance/portability/readability checks), and
`tests/.clang-tidy`. External dependencies under `external/` are treated as
system headers and excluded from linting/analysis. Pre-commit runs
clang-format, clang-tidy on staged sources, cppcheck and tests. CI runs Linux
tests (`.github/workflows/tests.yml`) and formatting/static analysis
(`.github/workflows/code-quality.yml`); sanitizer workflows are manual.

## Documentation

```bash
just doc
# output: build/docs/html/index.html
```

`just doc` configures the `docs` preset, fetches `doxygen-awesome-css` via
FetchContent, configures `docs/Doxyfile.in` into `build/docs/Doxyfile` and runs
Doxygen. See [doxygen.md](doxygen.md) for configuration and comment conventions.
Markdown documentation under `docs/` and the module READMEs under `src/` and
`include/` are the primary hand-written references.

## Flutter UI

`reader_ui/` is a `dart:ffi` client over `reader_capi`. Build the native
library first (for example with `just test`), then from `reader_ui/`:

```bash
export PATH=/home/alex/development/flutter/bin:$PATH
flutter pub get
flutter analyze
flutter test        # widget tests + real FFI integration test
```

Run the Linux desktop app with `flutter run -d linux` (requires GTK 3
development packages). Set `READER_CAPI_LIB`, `READER_LIBRARY_DB`,
`READER_MODEL_PATH` and `READER_MODEL_LANGUAGE` to override defaults. Details:
[flutter-ui.md](flutter-ui.md) and [capi.md](capi.md).

## Repository layout

```
include/reader/        Public C++ headers (App, Audio, Storage, Text, Sync,
                       Logging, capi, Timer)
src/Core/              reader_core aggregation CMake target
src/Audio/             AudioFilesBase, Decoder, AudioTranscriber
src/Storage/           BookStore + schema migrations
src/Text/              TextNormalizer, TextImporter, TextStore, model
src/Sync/              Aligner, SyncService, SyncStore, SyncMap, SentenceIndex
src/App/               JobScheduler, LibraryService, BookSession,
                       SyncPipeline, SyncOrchestrator, TranscriberPool,
                       PlaybackController
src/Capi/              reader_capi C ABI + JsonWriter
tools/demo/            CLI demo executable "reader_demo" (dev harness)
reader_ui/             Flutter app (native FFI backend, screens, widgets, tests)
tests/                 GoogleTest suites per module
docs/                  Architecture, schema, API/usage and topic guides
cmake/                 CMake helper modules/tools (format, lint)
justfile               Cross-platform development recipes
CMakePresets.json      Configure/build/test presets (Conan toolchains)
```

For architecture and data flow see [architecture.md](architecture.md); for
module internals see the READMEs linked from [docs/README.md](README.md).

## CLI demo

```bash
./build/debug/tools/reader_demo [bookDir] [modelPath] [textPath] [language]
```

Or `just demo [bookDir] [modelPath] [textPath] [language]` from the repository
root.

Defaults: `books/my-book`, `external/whisper.cpp/models/ggml-tiny.bin`, automatic
text detection (`.txt`/`.fb2`/`.epub` in the book directory or its parent) and
automatic language detection. The demo exercises audio metadata, text import,
nodes/tokens, search, alignment, anchors/sync map and (when a model is present)
a short chunked transcription/sync flow.

## Common issues

- **Preset configure fails in `conan_toolchain.cmake`**: run `just conan-debug`
  (or `just conan-release`) first.
- **Missing Whisper/SQLite submodule sources**: run
  `git submodule update --init --recursive`.
- **`Logging::Get()` throws "Logger is not initialized"**: call
  `Logging::Init()` at startup; tests/library entry points may initialize it
  themselves.
- **Docs look unstyled**: Doxygen needs network access once to fetch
  `doxygen-awesome-css`; after that it is cached in `build/docs/_deps`.
- **Flutter FFI test skips/fails to locate library**: run from `reader_ui/`
  after building `libreader_capi` (e.g. `just test`), or set
  `READER_CAPI_LIB`.
- **Linux Flutter build fails on GTK**: install GTK 3 development packages
  (`libgtk-3-dev`, `pkg-config`); widget/unit tests work headless without them.
