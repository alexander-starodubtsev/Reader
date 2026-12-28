# Tests

Tests use GoogleTest (fetched by CMake) and are registered with
`gtest_discover_tests`, so each suite/test can be run through `ctest` or the
test executable directly. Test audio is generated in temporary directories and
Whisper is mocked where needed; no model weights or fixture media are required.

## Running

```bash
just test                                  # configure/build preset tests + ctest
ctest --preset tests                        # after building
ctest --preset tests -R 'SyncTests'         # filter suites
./build/tests/tests/App/AppTests --gtest_filter='JobSchedulerTests.*'
```

Run test executables from the repository root or use `ctest --preset tests`
so relative paths and the C API library lookup resolve consistently. Sanitizer
variants are available via `just asan`, `just ubsan`, `just tsan`, `just msan`,
`just asan-ubsan`.

## Test layout

| Directory | Executable | Coverage |
| --- | --- | --- |
| `tests/Storage/` | `StorageTests` | `BookStore` open/prepare, schema migration, `book_meta`, locking/transaction helpers, error handling |
| `tests/Text/` | `TextTests` | Normalization/tokenization/versioning, TXT/FB2/EPUB import atomicity and no-op re-import, node/token queries, FTS5 queries/snippets/paging/sorting |
| `tests/Sync/` | `SyncTests` | `SyncMap` interpolation/monotonicity, `Aligner` local/global/fallback behavior, `AnchorStore`/`TranscriptStore`/`CoverageStore`, `SyncService` alignment and coverage, `SentenceIndex` |
| `tests/Audio/` | `AudioTests`, `TranscriberTests` | `AudioFilesBase` construction/scanning/refresh/errors/locate-by-time; `Decoder` decode/seeks/multi-file/sample-rate/determinism/edge cases; `TranscriberTests` links `reader_core` with `mock_whisper.cpp` to test `AudioTranscriber` without Whisper weights |
| `tests/App/` | `AppTests` | `JobScheduler` priority/preemption/cancel/dedupe, `LibraryService`, `BookSession` persistence/events, `SyncPipeline` cache/failure/cancellation, `SyncOrchestrator` planning/progress/invalidation, `PlaybackController` lifecycle/seek |
| `tests/Capi/` | `CapiTests` | C ABI lifecycle, JSON shapes, library/book/text/search/sync/playback/positions, error handling, event queue |

Helper header: `tests/Common/BookStoreTestFixture.hpp` provides temporary book
directories/databases. `tests/main.cpp` provides the shared `TestMain` library
linked by every executable.

## Flutter tests

Flutter widget tests and the real FFI integration test live in
`reader_ui/test/` and run with `flutter test` from `reader_ui/` after building
`libreader_capi` (for example via `just test`). The FFI test skips if the
library cannot be located. See [docs/flutter-ui.md](../docs/flutter-ui.md).

## Adding tests

- Add new test files to the corresponding `tests/<Module>/CMakeLists.txt`.
- Keep tests deterministic and self-contained: create temporary directories with
  unique names, generate audio programmatically, and use the fake/mock
  transcriber or `mock_whisper.cpp` rather than external models.
- Prefer behavior-level assertions on public APIs, concurrency invariants,
  persistence/restart paths and failure modes (malformed input, cancellation,
  missing files, schema mismatch).
- Run `just check-format` and `just verify` before submitting changes.
