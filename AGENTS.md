# AGENTS.md

## Build and test

Use the `justfile` recipes (CMake presets); do not invoke `cmake -S . -B build` directly — the presets provide the Conan toolchains and layout.

Fresh checkout setup:
1. `git submodule update --init --recursive` (needed: `external/whisper.cpp`, `external/sqlite_modern_cpp`).
2. `conan profile detect --force`
3. `just conan-debug` (default/conan `debug` dependencies; required before any preset, since `CMakePresets.json` points every preset at `build/conan/<preset>/conan_toolchain.cmake`).
4. `just test` (configures/builds preset `tests`, runs `ctest --preset tests`).

Other useful commands:
- `just build` / `just demo` — debug demo at `build/debug/tools/reader_demo` (`just run` is an alias for `demo`).
- `just gui` — build `reader_capi` and run the Flutter Linux desktop app; `just gui-test`, `just gui-build` for Flutter tests/bundle.
- `just asan|ubsan|tsan|msan|asan-ubsan` — build + ctest with sanitizers.
- `just format`, `just check-format` — clang-format 19 over `src include tests` (cross-platform CMake helper, excludes `external/`).
- `just lint [files...]` (clang-tidy, project files only), `just fix [files...]`, `just cppcheck`, `just quality` (format + lint + cppcheck), `just verify` (test + quality), `just coverage` (GCC only).
- Single gtest: `./build/tests/tests/Audio/AudioTests --gtest_filter='Suite.Test'` or `ctest --preset tests -R '<regex>'`.

Presets require CMake >= 4.0 (per `CMakeLists.txt`), Ninja, Conan-provided deps, and `sccache` (set as compiler launcher). Dev/debug presets use `build/conan/debug`; release presets use `build/conan/release` (`just test-release` runs `just conan-release` itself). The justfile avoids bash-specific commands so recipes work on Linux, macOS and Windows. Pre-commit runs clang-format, clang-tidy on staged sources, cppcheck and tests.

## Flutter UI and C API

- Flutter SDK 3.50.4 is installed at `/home/alex/development/flutter`; add its
  `bin/` to `PATH` for all Flutter commands:
  `export PATH=/home/alex/development/flutter/bin:$PATH`.
- Native C ABI: `include/reader/capi/reader_capi.h` / `src/Capi/reader_capi.cpp` build shared `reader_capi` (`build/tests/src/Capi/libreader_capi.so` in test preset). The engine owns the library registry, scheduler and open books; books own `BookSession`, `SyncPipeline`, `NullAudioOutput` and `PlaybackController`. All returned JSON strings are freed with `reader_free`; errors are thread-local via `reader_last_error`.
- Flutter app `reader_ui/` is a `dart:ffi` client:
  - `cd reader_ui && flutter analyze` — analyzer (a few style infos remain).
  - `cd reader_ui && flutter test` — widget tests plus real FFI test (the FFI test skips if `libreader_capi` is not built; run from repo root `just test` first, and run Flutter tests from `reader_ui/` so path resolution finds `../build/tests/src/Capi`).
  - `just gui` (or `cd reader_ui && flutter run -d linux`) — Linux desktop app; GTK 3 development packages are installed here. Android SDK is not installed. Widget tests work headless (`just gui-test`).
- Docs: `docs/capi.md` documents the C ABI, JSON shapes, lifecycle, thread-safety and Dart FFI resolution; `docs/flutter-ui.md` documents the Flutter app, env vars, tests, packaging and current limitations.
- Playback in the app/CAPI uses `NullAudioOutput` (silent real-time clock); a real platform `AudioOutput` adapter is still needed. With `model_path` empty, sync requests fail cleanly with `sync model path is not configured`.

## Project layout

- C++20 CMake project. `tools/demo/main.cpp` builds the `reader_demo` CLI demo tool (built at `build/<preset>/tools/reader_demo`). The Flutter app is the product entry point.
- `include/reader/` is the public API. `src/Core/` builds static lib `reader_core` from `src/Audio`, `src/Storage`, `src/Text` and `src/Sync` (audio, storage schema, text/FTS5, sync/alignment), linked with FFmpeg, SQLite, whisper.cpp, spdlog.
- `src/App/` builds static lib `reader_app` (UI-agnostic application services: `JobScheduler`, `LibraryService`, `BookSession`, `SyncPipeline`, `TranscriberPool`, `PlaybackController`) linking `reader_core`.
- `src/Capi/` builds shared `reader_capi` (C ABI over `reader_app`), linked with `POSITION_INDEPENDENT_CODE ON` (set globally in root `CMakeLists.txt`).
- `reader_ui/` is the Flutter application (Material 3 UI, `lib/native` FFI/backend, `lib/screens`, `lib/widgets`, `test/`).
- Tests use GoogleTest (fetched by CMake) with `gtest_discover_tests`: `AudioTests`, `StorageTests`, `TextTests`, `SyncTests`, `AppTests` (in `tests/App`), and `CapiTests` (in `tests/Capi`). `TranscriberTests` links `reader_core` while `tests/Audio/Transcriber/mock_whisper.cpp` satisfies the Whisper symbols. Test audio is generated in temp dirs, so no fixtures/model needed for tests.
- The demo tool expects a book directory `books/my-book` and model `external/whisper.cpp/models/ggml-tiny.bin` by default (hardcoded in `tools/demo/main.cpp`); `books/` and model weights are not committed.

## Docs and config

- `docs/audio-library.md` documents public audio API behavior and thread-safety; `docs/logging.md` documents `Logging::Init()`/`Get()`.
- `docs/capi.md` and `docs/flutter-ui.md` document the C ABI and Flutter client; `docs/PROJECT_PLAN.md` tracks architecture/milestones/status.
- Formatting: `.clang-format` (LLVM, 4 spaces, 100 cols); static analysis: `.clang-tidy` (bugprone/performance/portability/readability); pre-commit runs clang-format v19.1.0, clang-tidy on staged sources, cppcheck and tests.
- Active CI: `.github/workflows/tests.yml` builds and runs tests on Linux; `.github/workflows/code-quality.yml` runs formatting plus clang-tidy and cppcheck; `.github/workflows/sanitizers.yml` is manual (`workflow_dispatch`). External dependencies are treated as system headers and excluded from clang-tidy/cppcheck diagnostics.
