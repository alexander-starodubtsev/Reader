# Reader

Local, offline audiobook + ebook reader with synchronized audio and text.

## Building

This project uses CMake presets, Conan 2, Ninja, `just`, and `sccache`.
Use the `justfile` recipes rather than invoking CMake directly, because the
presets consume the Conan-generated toolchains under `build/conan/`.

Fresh checkout setup:

```bash
git submodule update --init --recursive
conan profile detect --force
just conan-debug
just build
just run
```

Run the tests:

```bash
just test
```

Run code quality checks:

```bash
just check-format   # clang-format 19 check
just lint           # clang-tidy on project code (external/ excluded)
just cppcheck       # cppcheck on project code (external/ excluded)
just quality        # check-format + lint + cppcheck
just verify         # test + quality
```

Pre-commit runs formatting, clang-tidy on staged sources, cppcheck and tests.
See `just --list` for all available presets and recipes (release, sanitizers,
coverage, formatting, linting, documentation).

Reader takes optional CLI arguments:

```bash
./build/debug/src/Reader [bookDir] [modelPath] [textPath] [language]
```

Defaults are `books/my-book`, `external/whisper.cpp/models/ggml-tiny.bin`, and
automatic text/language detection.

The Flutter UI lives in `reader_ui/`. See `docs/flutter-ui.md` for its setup and
tests.

## Requirements

- CMake >= 4.0
- C++20 compiler (GCC / Clang / MSVC)
- Ninja
- Conan 2 and `just`
- `sccache` (configured as the compiler launcher in the presets)
- Flutter SDK (for `reader_ui/`)
- FFmpeg development libraries (`libavformat`, `libavcodec`, `libswresample`, `libavutil`)
- SQLite3 with FTS5
- zlib
- A Whisper model, e.g. `external/whisper.cpp/models/ggml-tiny.bin`

Dependencies fetched or vendored by the build/Conan include spdlog, whisper.cpp,
and sqlite_modern_cpp (submodules under `external/`).
