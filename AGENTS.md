# AGENTS.md

## Build and test

Use the `justfile` recipes (CMake presets); ignore the `Makefile` and README `cmake -S . -B build` commands — they skip Conan toolchains and use a layout the presets do not use.

Fresh checkout setup:
1. `git submodule update --init --recursive` (needed: `external/whisper.cpp`, `external/sqlite_modern_cpp`).
2. `conan profile detect --force`
3. `just conan-debug` (default/conan `debug` dependencies; required before any preset, since `CMakePresets.json` points every preset at `build/conan/<preset>/conan_toolchain.cmake`).
4. `just test` (configures/builds preset `tests`, runs `ctest --preset tests`).

Other useful commands:
- `just build` / `just run` — debug app at `build/debug/src/Reader`.
- `just asan|ubsan|tsan|msan|asan-ubsan` — build + ctest with sanitizers.
- `just format`, `just check-format` — clang-format over `src include tests` (CI clang-format job checks tracked C/C++ excluding `external/`).
- `just lint` (clang-tidy), `just cppcheck`, `just verify` (test + format + lint + cppcheck), `just coverage` (GCC only).
- Single gtest: `./build/tests/tests/Audio/AudioTests --gtest_filter='Suite.Test'` or `ctest --preset tests -R '<regex>'`.

Presets require CMake >= 4.0 (per `CMakeLists.txt`), Ninja, Conan-provided deps, and `sccache` (set as compiler launcher). `just test-release` needs `just conan-release` first; dev presets use `build/conan/debug`.

## Project layout

- C++20 CMake project (README's C++17 is stale). `src/main.cpp` builds the `Reader` executable.
- `include/reader/` is the public API; `src/Audio/` builds static lib `reader_audio` (`AudioFilesBase`, `Decoder`, `AudioTranscriber`) linked with FFmpeg, SQLite, whisper.cpp, spdlog.
- Tests use GoogleTest (fetched by CMake) with `gtest_discover_tests`; `AudioTests` covers Decoder/AudioFilesBase, `TranscriberTests` compiles `AudioTranscriber.cpp` alone against `tests/Audio/Transcriber/mock_whisper.cpp` (no whisper link). Test audio is generated in temp dirs, so no fixtures/model needed for tests.
- App runtime expects a book directory `books/my-book` and model `external/whisper.cpp/models/ggml-tiny.bin` (hardcoded in `src/main.cpp`); `books/` and model weights are not committed.

## Docs and config

- `docs/audio-library.md` documents public audio API behavior and thread-safety; `docs/logging.md` documents `Logging::Init()`/`Get()`.
- Formatting: `.clang-format` (LLVM, 4 spaces, 100 cols); static analysis: `.clang-tidy` (bugprone/performance/portability/readability); pre-commit runs clang-format v19.1.0.
- Active CI (`.github/workflows/code-quality.yml`) only checks formatting; tests and sanitizer workflows are commented out.
