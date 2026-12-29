# Architecture

Reader is split into a UI-agnostic C++ core, an application-service layer, a
stable C ABI and a Flutter client. This document describes the module
boundaries, data model, runtime flows and concurrency rules. For per-module
details see the README files under `src/`.

## Layers and dependency direction

```
+--------------------------------------------------------------+
| reader_ui/ (Flutter, dart:ffi)                               |
+------------------------------+-------------------------------+
                               | C ABI (char* JSON, opaque handles)
+------------------------------v-------------------------------+
| src/Capi/reader_capi.cpp      (ReaderEngine, ReaderBook)     |
+------------------------------+-------------------------------+
                               | C++ service API
+------------------------------v-------------------------------+
| src/App/ (reader_app)                                        |
| JobScheduler | LibraryService | BookSession | SyncPipeline   |
| SyncOrchestrator | TranscriberPool | PlaybackController     |
+------------------------------+-------------------------------+
                               | C++ core API
+------------------------------v-------------------------------+
| src/Core/ (reader_core)                                      |
| Audio (FFmpeg, whisper.cpp) | Storage (SQLite)                |
| Text (normalizer, importer, FTS5) | Sync (aligner, maps)     |
+--------------------------------------------------------------+
       | dependencies: FFmpeg, SQLite3/FTS5, whisper.cpp, spdlog
```

Build targets:

| Target | Type | Defined in | Notes |
| --- | --- | --- | --- |
| `reader_core` | static | `src/Core/CMakeLists.txt` | No UI or scheduling code |
| `reader_app` | static | `src/App/CMakeLists.txt` | Links `reader_core` |
| `reader_capi` | shared | `src/Capi/CMakeLists.txt` | PIC; links `reader_app` |
| `reader_demo` | executable | `tools/CMakeLists.txt` | CLI demo harness in `tools/demo/main.cpp` |

Dependency rules:

- `reader_core` never depends on `reader_app`, `reader_capi` or Flutter.
- `reader_app` never depends on the C ABI.
- `src/Text` does not depend on `src/Sync`; `Sync` may use `Text` and `Storage`;
  `Audio` uses `Storage` for metadata/progress and `Sync/Transcript.hpp` for the
  structured transcript type.
- Shared logging lives in `include/reader/Logging/logging.hpp` (header-only over
  spdlog).

## Persistence model

### Per-book database

Every book directory is self-contained:

```
<bookDir>/
  audio files...                 (mp3, m4a, m4b, flac, ogg, ...)
  optional text file (txt/fb2/epub or user-selected path)
  .book_cache/
    meta.db                      SQLite, WAL mode, schema version 3
```

`BookStore` normalizes the directory, opens `meta.db` with WAL,
`synchronous=NORMAL`, `foreign_keys=ON` and `busy_timeout=5000`, and applies
forward migrations. Tables:

- **v1:** `files`, `book_meta` (audio metadata, progress keys, document metadata)
- **v2:** `text_documents`, `text_nodes`, `tokens`, FTS5 virtual table
  `search_fts`
- **v3:** `transcripts`, `transcript_segments`, `transcript_words`, `anchors`,
  `coverage`, `processing_state`

See [database-schema.md](database-schema.md) for columns, indexes and migration
rules.

### Global library database

`LibraryService` manages a separate SQLite database (path supplied by the caller;
Flutter/C API configure a user-data path) containing the `books` table:
`id`, `book_dir` (unique), `title`, `author`, `text_path`, `text_format`,
`added_at`, `last_opened_at`. Deleting `.book_cache/` rebuilds derived state;
removing a registry entry does not touch book files.

## Modules

### Storage (`reader_core`)

- `BookStore` owns one `sqlite::database` and a recursive mutex. `lock()` returns
  a `std::unique_lock<std::recursive_mutex>`; `db()` returns the connection.
- `beginWrite()`/`commit()`/`rollback()` wrap short `BEGIN IMMEDIATE` write
  transactions.
- Recursive locking is intentional: `BookSession`/`SyncPipeline` may already
  hold the lock when calling into `TextStore`/`SyncStore` helpers.
- Rule: never hold the lock across FFmpeg decoding or Whisper transcription.
  Prepare/parse outside the lock, persist inside a short transaction.

### Audio (`reader_core`)

- `AudioFilesBase` scans supported audio files recursively (skipping
  `.book_cache`), probes metadata with FFmpeg, orders files naturally
  (`file2` before `file10`), caches duration/codec/bitrate/size/mtime in
  `files`, and exposes duration/total-time/locate-by-time plus `book_meta`
  helpers (`position:` progress keys).
- `Decoder` is a single-threaded sequential/multi-file FFmpeg decoder with
  resampling (`libswresample`) to an `AudioTarget` (F32 interleaved; predefined
  `AudioTarget::whisper()` = 16 kHz mono, `AudioTarget::playback()` = 48 kHz
  stereo). Supports exact seeks (decode/discard) and fast keyframe seeks, plus
  relative jumps. One decoder per worker thread.
- `AudioTranscriber` wraps whisper.cpp behind a PImpl. It loads the model in the
  constructor, supports language auto-detection/override, and returns either
  plain text or structured `TranscriptResult` with segment/word timings
  (absolute times via `chunkStartSeconds`). Not thread-safe; pooled in
  `reader_app`.

### Text (`reader_core`)

- Canonical model: one `TextDocument` plus a hierarchy of `TextNode`s
  (`Document`, `Chapter`, `Heading`, `Paragraph`, `Sentence`) with display and
  normalized text and UTF-8 byte offsets. `TextToken` records normalized tokens
  with node/token/global indices and display/normalized spans.
- `TextNormalizer` folds Latin/Cyrillic case, maps `ё -> е`, strips common
  diacritics, maps fullwidth ASCII, treats punctuation/hyphens as separators,
  preserves display byte offsets, normalizes line endings/BOM, and computes
  FNV-1a content hashes. Version constants invalidate stale indexes.
- `TextImporter` parses TXT, FB2 and EPUB (minimal built-in ZIP/XML readers, no
  external unzip or XML dependency) and persists nodes/tokens/FTS5 entries
  atomically. Re-importing identical content with the same versions is a no-op.
- `TextStore` reads nodes/tokens/document metadata and runs FTS5 `MATCH`
  queries with plain terms (AND), quoted phrases, prefix matching, snippets,
  paging and BM25 or text-order sorting. Hits map back to node/token/display
  byte spans. No linear full-text substring scans.

### Sync (`reader_core`)

- `TranscriptResult` → `flattenTranscriptTokens()` produces normalized
  `TranscriptToken`s with absolute times (word timings split proportionally when
  a word tokenizes into multiple tokens).
- `AnchorStore` persists monotonic audio→text anchors with confidence, status
  (`Tentative`/`Confirmed`/`Rejected`), algorithm and model version. Invalid or
  non-monotonic anchors are rejected; same-time replacement requires equal or
  higher confidence.
- `SyncMap` builds a sorted active anchor sequence and interpolates:
  `audioToText` clamps outside the mapped range; `textToAudio` returns
  `nullopt` outside it.
- `TranscriptStore` caches structured transcripts keyed by
  `contentHash|model|language|optionsHash` (chunk times excluded; times are
  rebased on load).
- `CoverageStore` tracks `Processed`/`Failed`/`Unresolved` ranges with retry
  count/error/version and arbitrary `processing_state` checkpoints.
- `SyncService` coordinates alignment: predicts the expected text token from the
  previous anchor and measured speaking rate, expands a bounded text window
  geometrically, runs `Aligner` (candidate diagonals seeded from rare token
  matches + prediction, banded semi-global DP, confidence from matched fraction,
  score and margin), persists anchors/coverage and answers map queries.
- `SentenceIndex` is an immutable binary-searchable list of sentence spans used
  by the orchestrator for sentence snapping and progress.

### Application services (`reader_app`)

- `JobScheduler`: bounded worker pool, priority queues P0–P4, dedupe/replace by
  `(bookId, kind, dedupeKey)`, cooperative cancellation via
  `JobContext::checkpoint()`, reserved foreground workers so P3/P4 never starve
  P0–P2, `waitIdle()`/`shutdown()`.
- `LibraryService`: thread-safe global book registry; `LibraryBook` metadata,
  text source association, most-recently-opened listing.
- `BookSession`: per-book facade owning `BookStore`, optional `AudioFilesBase`
  (sharing the store), `TextStore` and `SyncService`. Exposes text/search/sync
  methods, persists text/audio positions in `book_meta`, and publishes
  `BookEvent`s (`TextImported`, `SyncMapChanged`, `PositionChanged`). Performs
  no background work itself.
- `Transcriber` / `TranscriberPool`: abstract ASR interface + bounded lazy pool.
  `TranscriberPool::acquire()` returns a RAII `Lease`; share one pool across
  books to cap Whisper memory.
- `SyncPipeline`: per-book chunked synchronization. Processes chunk ranges:
  check coverage → load cached transcript or decode + transcribe → align and
  persist anchors/coverage → emit `SyncMapChanged`. Request APIs submit/dedupe
  jobs in `JobScheduler`; cancellation propagates through `JobContext`.
- `SyncOrchestrator`: multi-book focus-driven planner. `attachBook` builds a
  shared-pool pipeline + `SentenceIndex` and invalidates stale anchors/coverage
  based on `audioFingerprint|model|languages|textHash` stored in
  `processing_state`. Focus planning: P0 current chunk, P1 ahead/behind
  prefetch, P2 remainder of focused book, P3 idle round-robin other books.
  Progress is computed from persisted coverage with retry limits. See
  [SYNC_ORCHESTRATOR.md](SYNC_ORCHESTRATOR.md).
- `PlaybackController`: decodes 48 kHz stereo float audio on a worker thread
  into an `AudioOutput` sink with a small buffer, applies asynchronous seeks,
  and reports position from the output clock. `NullAudioOutput` provides a
  silent real-time clock for headless/CI use. Platform audio adapters are not
  implemented yet; playback rate is fixed at 1.0x.

### C API (`reader_capi`)

`ReaderEngine` owns the library, scheduler, one `SyncOrchestrator` with a
shared transcriber pool, open-books map and bounded event queue (oldest dropped
when full). `ReaderBook` owns a `BookSession`, a `NullAudioOutput` and a
`PlaybackController`, plus event subscription; sync intents/progress/events are
delegated to the engine-owned orchestrator and books detach on close. Every
exported function validates handles/arguments inside a
`guard()` wrapper that clears/captures a thread-local error string, catches
exceptions and returns `NULL`/`0`/`NaN` on failure. Strings returned as `char*`
are heap allocated and released with `reader_free()`. JSON shapes and lifecycle
are documented in [capi.md](capi.md).

## End-to-end flows

### Opening a book and importing text

1. `LibraryService::addBook()` registers the normalized directory in
   `library.db`.
2. `BookSession::prepare(true)` opens/migrates `BookStore`, then `AudioFilesBase`
   scans/probes audio into `files` (sharing the Store).
3. `TextImporter::importFile()` parses TXT/FB2/EPUB outside the lock, then
   replaces `text_documents`/`text_nodes`/`tokens`/`search_fts` in one
   transaction. `BookSession` emits `TextImported`.
4. Text is immediately readable and searchable through `TextStore`; none of
   this waits for transcription.

### Background synchronization

1. Caller reports focus (`SyncOrchestrator::setFocus`, through CAPI focus
   setters/saved-position/playback hooks, or explicit `requestSyncAt`/
   `requestSyncAroundAudio`).
2. `JobScheduler` runs a P0/P1/P2 job on a worker.
3. `SyncPipeline::processRange` splits the range into chunk indices:
   - skip chunks covered for the current algorithm version;
   - reuse a cached transcript if `TranscriptStore` has one;
   - otherwise decode the chunk with one `Decoder` (Whisper target) and
     transcribe through a pooled `Transcriber` lease;
   - persist the transcript, call `SyncService::alignTranscript()`, which
     predicts a text window, runs `Aligner`, and persists an anchor and
     coverage;
   - record failures as `Failed`/`Unresolved` coverage so retries can be
     bounded and inspected; cancellation unwinds via `JobCancelled`.
4. Readers query `SyncService::syncMap()` / `audioToText()` / `textToAudio()`
   or `BookSession` equivalents; results improve progressively as anchors
   arrive. `SyncMapChanged` notifies listeners (marshalled by UI adapters).

### Playback

`PlaybackController` reads 48 kHz stereo float frames from a `Decoder` on its
worker thread, pushes them to `AudioOutput`, and periodically recomputes
`position = anchorSeconds + output.playedSeconds()`. `seekTo()` immediately
updates the visible pending position and asks the worker to seek/flush. State
transitions (`Stopped`, `Playing`, `Paused`, `Ended`) are delivered as
`PlaybackEvent`s. In headless/C API mode `NullAudioOutput` consumes frames at
real-time pace and discards samples.

## Concurrency and lifetimes

| Component | Thread safety | Lifetime / ownership rules |
| --- | --- | --- |
| `BookStore` | Thread-safe via recursive mutex | Shared by reference; must outlive storage components |
| `AudioFilesBase` | Thread-safe public API | Must outlive `Decoder`s using it |
| `Decoder` | Not thread-safe; one per worker | Must not outlive `AudioFilesBase` |
| `AudioTranscriber` | Not thread-safe | Owned/leased by `TranscriberPool` |
| `TextStore` / `SyncService` / `*Store` | Serialize through `BookStore` | Reference `BookStore` |
| `SentenceIndex` | Immutable after build | Rebuild after text re-import |
| `JobScheduler` | Thread-safe | Outlives jobs, pipelines, orchestrator |
| `LibraryService` | Thread-safe | Engine-level service |
| `BookSession` | Thread-safe public API; listeners called on emitting thread | Outlives `SyncPipeline`/`SyncOrchestrator` references to it |
| `SyncPipeline` | Request/cancel thread-safe | Destroy before scheduler/session; joins active work |
| `SyncOrchestrator` | Thread-safe | Destroy before scheduler and attached sessions |
| `TranscriberPool` | Thread-safe | Outlives pipelines leasing from it |
| `PlaybackController` | Thread-safe | Destroy before `AudioFilesBase` and `AudioOutput` |
| `ReaderEngine` / `ReaderBook` | C ABI thread-safe with handle lifetime rules | Close books before engine; engine closes leftovers |

Listener callbacks (`BookSession`, `SyncOrchestrator`, `PlaybackController`)
may run on worker threads; UI layers must marshal to their UI thread and must
not block in callbacks.

## Error handling and observability

- C++ APIs throw `std::runtime_error` for I/O, database, FFmpeg/Whisper and
  invariant failures; invalid language codes throw `std::invalid_argument`.
  Job tasks should let `JobCancelled` propagate; other exceptions are logged and
  swallowed by the scheduler worker.
- Logging uses spdlog via `Logging::Init()`/`Logging::Get()` (logger name
  `"app"`, console + rotating file). See [logging.md](logging.md).
- The C ABI translates exceptions into thread-local messages via
  `reader_last_error()` and reports progress/events through JSON snapshots and
  the polled event queue.
- Sync persistence makes failures observable: `coverage` rows hold status,
  retry count and error text; transcripts cache `noSpeech`; orchestrator
  progress exposes `Unavailable`, `Idle`, `Working`, `Complete`, `Degraded`.

## Extension points

- Implement `Transcriber` for another ASR engine and pass a factory to
  `TranscriberPool`/`SyncPipeline`.
- Implement `AudioOutput` for a real platform audio sink and inject it into
  `PlaybackController`.
- Add text formats in `TextImporter` (parse into the canonical node/token
  model, keep import atomic and bump versions when normalization changes).
- Add C ABI functions following the checklist in
  [src/Capi/README.md](../src/Capi/README.md).
