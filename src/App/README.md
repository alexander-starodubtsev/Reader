# Application Services (`reader_app`)

Header prefix: `include/reader/App/`  
Sources: `src/App/`

`reader_app` is the UI-agnostic service layer between `reader_core` and any
frontend (the `reader_capi` C ABI / Flutter app, or the CLI). It owns worker
scheduling, the global library registry, per-book sessions, background sync
orchestration, transcriber pooling and playback.

## Components

| Component | Header | Role |
| --- | --- | --- |
| `JobScheduler` / `JobContext` | `JobScheduler.hpp` | Bounded worker pool, P0–P4 priority queues, dedupe/replace, cooperative cancellation, reserved foreground capacity |
| `LibraryService` | `LibraryService.hpp` | Global `library.db` registry of known book directories and metadata |
| `BookSession` | `BookSession.hpp` | Opens one book (`BookStore`, optional `AudioFilesBase`, `TextStore`, `SyncService`), text/search/sync APIs, saved positions, `BookEvent` listeners |
| `Transcriber` / `TranscriberPool` | `Transcriber.hpp` | Abstract ASR interface, Whisper implementation factory, bounded pool of contexts leased to jobs |
| `SyncPipeline` | `SyncPipeline.hpp` | Per-book chunked sync: coverage → transcript cache → decode → transcribe → align → persist, request/cancel APIs |
| `SyncOrchestrator` | `SyncOrchestrator.hpp` | Multi-book focus-driven planner: P0 focus, P1 prefetch, P2 remainder, P3 idle other books; coarse progress/events |
| `PlaybackController` / `AudioOutput` / `NullAudioOutput` | `PlaybackController.hpp` | Decode-ahead playback worker, async seek, output abstraction and silent real-time null output |

## Scheduling model (`JobScheduler`)

`JobSpec` carries `bookId`, `kind`, optional `dedupeKey`, `priority` and a
`std::function<void(JobContext&)> task`.

Priorities (lower is more important):

| Priority | Use |
| --- | --- |
| `P0UserImmediate` | Current playhead / requested destination |
| `P1CurrentNear` | Prefetch/nearby validation around the playhead |
| `P2CurrentRest` | Remainder of the focused book |
| `P3OtherBooks` | Spare-capacity work for other books |
| `P4Maintenance` | Cleanup/reindex/compaction |

- Workers pick the lowest priority number first, FIFO within a priority.
- `reservedForeground` (default 1 when `workerCount > 1`) keeps P3/P4 jobs from
  occupying the last workers while foreground work exists.
- Dedupe key is scoped to `(bookId, kind, dedupeKey)`: a new job with equal or
  lower importance keeps an existing pending job; a higher-priority job
  replaces/cancels it; running duplicates are cancelled if the new job is at
  least as important.
- Tasks must call `context.checkpoint()` at safe boundaries and let
  `JobCancelled` unwind. Other exceptions are logged and swallowed by the
  worker; persistent progress belongs to task state in SQLite, not the queue.

## Library registry (`LibraryService`)

SQLite database (default configured by callers; C API/Flutter use a user data
path) with a `books` table: `id`, `book_dir` (unique), `title`, `author`,
`text_path`, `text_format`, `added_at`, `last_opened_at`. Per-book data stays in
`.book_cache/meta.db`.

```cpp
LibraryService library("/path/to/library.db");
library.prepare();
auto book = library.addBook("/books/my-book", "My Book", "Author");
library.setTextSource(book.id, "story.epub");
library.touchOpened(book.id);
auto shelf = library.listBooks();
```

Methods are thread-safe; `addBook` normalizes the directory, validates it
exists and updates metadata if already registered; `setTextSource` resolves
relative paths against the book directory and infers format from extension.
`prepare()` is idempotent and migrates schema version 1.

## `BookSession`

`BookSession` is the per-book facade used by UI/CAPI:

```cpp
BookSession session("books/my-book");
session.prepare(/*prepareAudio=*/true);     // store + optional audio scan
session.importTextFile("story.txt");
auto nodes = session.nodes();
auto results = session.search("word");
auto map = session.syncMap();
session.saveTextPosition(pos);
int id = session.subscribe([](const BookEvent& e) { /* ... */ });
```

- Constructor normalizes the directory and creates `BookStore`, `TextStore`,
  `SyncService`.
- `prepare()` opens/migrates the store and, when requested, creates and
  prepares `AudioFilesBase` sharing that store.
- Text import methods emit `BookEventType::TextImported`; sync pipeline/orchestrator
  emit `SyncMapChanged`; position saves emit `PositionChanged`.
- Listeners run synchronously on the emitting thread; exceptions are swallowed
  and logged. Unsubscribe with the returned id.
- A session performs no background work itself.
- Position keys: `reader.text_position` in `book_meta` (serialized
  `nodeId|tokenIndex|globalTokenIndex|charOffset`) and `position:listen` for
  audio seconds.

## `TranscriberPool`

- `Transcriber` has `setLanguage()` and
  `transcribe(samples, chunkStartSeconds)`.
- `makeWhisperTranscriber(modelPath)` wraps `AudioTranscriber`.
- `TranscriberPool(factory, maxContexts)` lazily creates contexts up to the cap
  and blocks `acquire()` when all are busy; a `Lease` returns its context on
  destruction/reset. `maxContexts` is clamped to at least 1.
- Share one pool across books (`SyncOrchestrator` owns it) to cap Whisper
  memory.

## `SyncPipeline`

Per-book chunk pipeline (`kind="sync"` jobs in `JobScheduler`):

- Config: `modelPath`, `modelVersion` (defaults to model filename stem),
  `language`, `optionsHash`, `chunkSeconds` (default 30), `algorithmVersion`,
  `AlignmentConfig`, `maxTranscribers`.
- Chunk grid: `[i*chunk, min(total,(i+1)*chunk))`; `lastChunkIndex`,
  `chunkBounds`, `chunkContentHash`, `audioFingerprint` helpers.
- `processRange(context, start, end)` processes overlapping chunks: skips
  covered ranges (matching algorithm version), loads cached transcripts or
  decodes via one `Decoder` and transcribes via the pool, persists transcripts,
  calls `SyncService::alignTranscript()`, emits `SyncMapChanged`. Failed chunks
  are recorded as coverage failures and do not abort remaining chunks;
  `JobCancelled` propagates.
- `requestRange()` and `requestAround(center, behind, ahead, priority)` submit
  deduped scheduler jobs; `cancelAll()` cancels this pipeline's jobs.
- Destructor cancels jobs and waits for active pipeline jobs to unwind.
- Constructors accept either a factory (pipeline owns pool) or a shared
  `TranscriberPool&` (orchestrator case).

## `SyncOrchestrator`

Focus-driven multi-book scheduler (details and design contract in
[docs/SYNC_ORCHESTRATOR.md](../../docs/SYNC_ORCHESTRATOR.md)). Public surface:

```cpp
JobScheduler scheduler;
OrchestratorConfig cfg;
SyncOrchestrator orch(scheduler, cfg, factory);
orch.attachBook(session.bookDir(), session);
orch.setFocus(Focus{bookId, ReadingMode::Audio, {}, playheadSeconds, true});
orch.requestSyncAt(bookId, textPosition);
orch.requestSyncAroundAudio(bookId, seconds);
auto progress = orch.progress(bookId);
orch.subscribe([](const OrchestratorEvent&) {});
```

Behavior highlights:

- Attach creates a shared-pool `SyncPipeline`, builds a `SentenceIndex`, checks
  invalidation signature (`audioFingerprint|model|languages|textHash` stored in
  `processing_state`; mismatch clears anchors/coverage), subscribes to
  `TextImported`, and replans.
- `setFocus` maps text positions to approximate audio (via `SyncMap` or linear
  estimate) and plans: P0 focus chunk, P1 prefetch ahead/behind, P2 rest of
  focused book; if no focused work remains and background is enabled, P3
  round-robins one chunk across other unfinished books.
- `requestSyncAt`/`requestSyncAroundAudio` set focus to the destination;
  `setBackgroundProcessing(false)` suppresses P2/P3 (P0/P1 still run).
- Progress is computed from persisted coverage per chunk; states:
  `Unavailable`, `Idle`, `Working`, `Complete`, `Degraded`. Failed chunks are
  retried up to `maxChunkRetries` (via coverage retry counts), then treated as
  exhausted. Events are emitted on progress changes (≥1% fraction or state
  change), completion and degradation. `progress.pendingJobs` reports in-flight
  chunks.
- `detachBook` cancels that book's jobs and waits for its active jobs to finish;
  `shutdown()` cancels and waits for all orchestrator jobs. The scheduler must
  outlive the orchestrator.

## `PlaybackController`

- `AudioOutput` is the platform sink abstraction: `open`, `close`, `start`,
  `pause`, `flush`, `write(samples, frames)`, `playedSeconds()`.
- `NullAudioOutput` discards samples and simulates real-time consumption from a
  queue; used by tests/CLI/CAPI until platform adapters exist.
- `PlaybackController` decodes 48 kHz stereo float via `Decoder` on a worker
  thread, keeps ~1.5 s buffered, feeds the output, reports position from
  `anchorSeconds + output.playedSeconds()`, and applies seeks asynchronously
  (`position()` immediately reflects a pending seek target).
- States: `Stopped`, `Playing`, `Paused`, `Ended`; listener receives
  `PlaybackEvent` on transitions. `play()` at `Ended` restarts from 0.
- `waitUntilSeekApplied()` blocks until pending seek is applied.
- Playback speed control is not implemented yet.
- Lifetime: controller must be destroyed before its `AudioFilesBase` and
  `AudioOutput`.

## Threading summary

- `JobScheduler` worker threads execute pipeline/orchestrator chunks.
- `BookSession` methods are thread-safe; listeners run on caller/worker threads
  and should marshal to the UI thread.
- `LibraryService`, `SyncPipeline` request/cancel, and all `SyncOrchestrator`
  methods are thread-safe.
- `PlaybackController` is thread-safe; it owns one worker thread.
- `BookSession`/`AudioFilesBase`/`TranscriberPool`/`JobScheduler` must outlive
  services referencing them; destroy pipelines before their session/scheduler
  and orchestrator before the scheduler.
