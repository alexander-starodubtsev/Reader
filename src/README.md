# Reader C++ Sources

This directory contains all native C++ code. The code is split into a
UI-agnostic core library (`reader_core`), an application-service library
(`reader_app`), the shared C ABI (`reader_capi`), and the `Reader` CLI demo
executable.

## Targets

| Target | Type | CMake directory | Sources | Purpose |
| --- | --- | --- | --- | --- |
| `reader_core` | static library | `src/Core` | `Audio/`, `Storage/`, `Text/`, `Sync/` | Audio decoding/transcription, SQLite storage, canonical text + FTS5 search, anchors/alignment |
| `reader_app` | static library | `src/App` | `src/App/` | Scheduler, library registry, book sessions, transcriber pool, sync pipeline/orchestrator, playback |
| `reader_capi` | shared library | `src/Capi` | `src/Capi/` | Stable C ABI over `reader_app` (used by Flutter via `dart:ffi`) |
| `Reader` | executable | `src` | `main.cpp` | End-to-end demo/smoke CLI that exercises audio, text, sync, anchors and the orchestrator |

All targets use C++20 and expose headers from `include/reader/`.

## Module map

| Directory | Header prefix | README | Responsibility |
| --- | --- | --- | --- |
| `src/Audio` | `reader/Audio/` | [Audio/README.md](Audio/README.md) | FFmpeg decoding/resampling, audio file scanning/probing, Whisper transcription wrapper |
| `src/Storage` | `reader/Storage/` | [Storage/README.md](Storage/README.md) | `BookStore`: per-book SQLite database, schema migrations, locking |
| `src/Text` | `reader/Text/` | [Text/README.md](Text/README.md) | Canonical text model, normalization/tokenization, TXT/FB2/EPUB import, FTS5 search |
| `src/Sync` | `reader/Sync/` | [Sync/README.md](Sync/README.md) | Structured transcripts, anchors, sync map, coverage/transcript stores, alignment engine |
| `src/App` | `reader/App/` | [App/README.md](App/README.md) | Application services: scheduling, library, sessions, sync pipeline/orchestrator, playback |
| `src/Capi` | `reader/capi/` | [Capi/README.md](Capi/README.md) | C ABI implementation, JSON serialization, event queue |
| `src/Core` | - | [Core/README.md](Core/README.md) | CMake aggregation target for the core modules |

## Dependency direction

```
reader_capi --> reader_app --> reader_core
Reader (CLI) --> reader_app --> reader_core
```

`reader_core` never depends on `reader_app` or the C ABI. `reader_app` never
depends on Flutter or the C ABI. The remaining `src/Logging/logging.hpp` and
`src/Timer.hpp` headers under `include/reader/` provide shared logging and a
small timing helper.

## Data flow overview

1. A book directory contains audio files and optionally a text file; per-book
   derived state lives in `<bookDir>/.book_cache/meta.db` owned by `BookStore`.
2. `AudioFilesBase` scans/probes audio into the `files` table; `Decoder` reads
   decoded PCM through FFmpeg target formats.
3. `TextImporter` parses TXT/FB2/EPUB into canonical nodes/tokens and an FTS5
   index; `TextStore` reads and searches them.
4. `AudioTranscriber` (via `TranscriberPool` in `reader_app`) transcribes
   chunks; `SyncService` aligns transcripts to text and persists anchors and
   coverage.
5. `SyncPipeline`/`SyncOrchestrator` schedule that work through `JobScheduler`.
6. `BookSession` exposes text/search/sync/positions/events; `PlaybackController`
   drives decoded audio into an `AudioOutput`.
7. `reader_capi` wraps the engine/books as opaque handles with UTF-8 JSON
   responses for the Flutter UI.

See [docs/architecture.md](../docs/architecture.md) for a deeper description.
