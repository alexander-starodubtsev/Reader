# Reader Developer Documentation

Reader is a local, offline audiobook and ebook reader that keeps book text and
spoken audio synchronized. It imports TXT/FB2/EPUB text into a canonical,
searchable model, decodes audiobooks through FFmpeg, transcribes audio with
whisper.cpp, aligns transcript timestamps to text anchors, and exposes the result
through UI-agnostic application services and a stable C ABI.

## Documentation map

- [Architecture](architecture.md) — layers, modules, data flow and threading.
- [Development guide](DEVELOPMENT.md) — setup, build, tests, quality and docs.
- [C++ API reference](api-reference.md) — public C++ types and entry points.
- [C++ usage guide](usage.md) — complete flows from import to playback.
- [C ABI reference](capi.md) — `reader_capi` lifecycle and JSON contracts.
- [Flutter UI](flutter-ui.md) — `reader_ui/` behavior and development.
- [Database schema](database-schema.md) — tables, indexes and migrations.
- [Doxygen setup](doxygen.md) — documentation tooling and conventions.
- [Project plan](PROJECT_PLAN.md) — architecture milestones and status.

## Layers

```
reader_capi (C ABI / JSON)        reader_ui (Flutter, dart:ffi)
             \                   /
              reader_app (services, scheduling, sessions)
                          |
              reader_core (audio, storage, text, sync)
```

`reader_core` contains no background threads or UI concerns. `reader_app` owns
worker scheduling, the library registry, per-book sessions, synchronization
pipelines, transcriber pooling and playback. `reader_capi` exposes the engine as
opaque handles returning UTF-8 JSON.

## Source modules

| Module | Header directory | Responsibility |
| --- | --- | --- |
| Storage | `include/reader/Storage` | Per-book SQLite cache and migrations |
| Audio | `include/reader/Audio` | Audio scanning, FFmpeg decoding, Whisper transcription |
| Text | `include/reader/Text` | Canonical text model, normalization, TXT/FB2/EPUB import, FTS5 search |
| Sync | `include/reader/Sync` | Transcript/anchor/coverage persistence, alignment, sync map |
| App | `include/reader/App` | Jobs, library registry, sessions, sync pipeline/orchestrator, playback |
| C API | `include/reader/capi` | Stable C ABI used by Flutter and other frontends |
| Shared | `include/reader/Logging`, `Timer.hpp` | Logging configuration and timing helper |

Each module also has a Markdown README under `src/<Module>/README.md` with
implementation details and examples.

## Building and testing

The project uses CMake presets, Conan 2, Ninja, `just` and `sccache`. From a
fresh checkout:

```bash
git submodule update --init --recursive
conan profile detect --force
just conan-debug
just test
```

Generate this documentation with `just doc` (output in
`build/docs/html/index.html`). See [DEVELOPMENT.md](DEVELOPMENT.md) for all
recipes, presets and troubleshooting notes.

## Core concepts

- **One book = one directory.** Audio files and optional text live in the book
  directory; all derived state is in `<bookDir>/.book_cache/meta.db`.
- **Global registry.** `LibraryService` keeps the list of known books in a small
  `library.db`; per-book content never lives in the global database.
- **Canonical text.** Import creates display text, normalized tokens with UTF-8
  byte spans, a node hierarchy (document/chapter/heading/paragraph/sentence) and
  an FTS5 index. Search is indexed and paged; alignment uses token spans.
- **Anchors and sync map.** Aligned transcript chunks produce monotonic
  audio-to-text anchors. `SyncMap` interpolates in both directions; tentative
  and confirmed anchors are distinguished.
- **Persistent, resumable work.** Chunk coverage, cached transcripts, anchors
  and orchestrator invalidation signatures are persisted so work survives
  restarts and only stale ranges are redone.
- **Cooperative background scheduling.** `JobScheduler` runs P0–P4 priority
  jobs with dedupe, cancellation checkpoints and reserved foreground capacity.
  `SyncOrchestrator` plans multi-book work around the user's focus.
- **Thread safety.** Storage access is serialized by `BookStore`'s recursive
  lock; `Decoder` and `AudioTranscriber` are not thread-safe and are owned by
  `PlaybackController` / `TranscriberPool` workers respectively.
