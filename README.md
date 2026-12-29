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
just demo      # C++ demo harness (alias: just run)
just gui       # Flutter desktop app (Linux by default)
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

The demo harness takes optional CLI arguments:

```bash
./build/debug/tools/reader_demo [bookDir] [modelPath] [textPath] [language]
```

Defaults are `books/my-book`, `external/whisper.cpp/models/ggml-tiny.bin`, and
automatic text/language detection.

The Flutter UI lives in `reader_ui/`. Run it on Linux desktop with `just gui`
(override the model with `READER_MODEL_PATH`, the Flutter binary with
`FLUTTER_BIN`, or the target device with `READER_DEVICE`). See
`docs/flutter-ui.md` for setup details and tests.

## Documentation

- [Documentation index](docs/README.md)
- [Architecture overview](docs/architecture.md)
- [Development guide](docs/DEVELOPMENT.md)
- [C++ API reference](docs/api-reference.md) and [usage guide](docs/usage.md)
- [C ABI reference](docs/capi.md) and [Flutter UI guide](docs/flutter-ui.md)
- [Database schema](docs/database-schema.md)
- Module guides: [sources](src/README.md), [Audio](src/Audio/README.md),
  [Storage](src/Storage/README.md), [Text](src/Text/README.md),
  [Sync](src/Sync/README.md), [App](src/App/README.md),
  [C API implementation](src/Capi/README.md),
  [public headers](include/README.md), [tests](tests/README.md)

Generate Doxygen HTML API documentation with:

```bash
just doc
# output: build/docs/html/index.html
```

See [docs/doxygen.md](docs/doxygen.md) for configuration and comment
conventions.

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
