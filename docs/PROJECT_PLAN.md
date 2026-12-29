# Reader — Project Plan

## 1. Product goal

Build a local, offline e-reader that synchronizes book text with audiobook audio. The user reads text and listens to audio in one interface; the application keeps the two aligned automatically, supports jumping between text and audio, and provides fast full-text search across the book.

The synchronization layer must be invisible in normal use:

- Opening a book, turning pages, searching, or jumping to a chapter must never wait for transcription or alignment.
- Work is done in the background, prioritized around the user's current reading/listening position.
- Only the foreground book window is guaranteed to be processed first; spare CPU is used to prepare other books the user has opened.
- Text search must never scan the whole book with a naive substring loop. It must use a prebuilt index so results are effectively immediate.
- Anchor/alignment search must exploit the previous anchor and the known approximate reading position instead of searching the entire book's text for every minute of audio.

### Success criteria

- Text is readable and searchable immediately after import, independent of audio alignment.
- Moving the playback position or jumping from a search result starts playback/reading without a blocking progress dialog; visible position is refined as background anchors arrive.
- Current-minute anchors are produced ahead of the playback position on normal hardware; navigation far from the preprocessed area triggers high-priority work for the destination first (local/sentence-level first, full-book work later).
- Anchors are sentence-snapped and looked up with binary search over indexed anchor/sentence arrays; fuzzy prediction windows, not full-book scans, bound every alignment.
- Once nearby foreground work is done, background preprocessing can use all remaining device capacity (leaving UI/playback headroom), persist results, and then automatically continue with other unfinished library books without slowing the current book.
- Search over a 100k–500k word book returns first results in interactive time and does not degrade linearly with book size in the UI thread.
- All synchronization, indexing, and transcription state survives restart and resumes from checkpoints; a completed book only needs page/sync-map reads until the user reopens it.

## 2. Current state and starting point

Implemented core (`reader_core`, FFmpeg + SQLite FTS5 + whisper.cpp + spdlog):

- `include/reader/Audio`, `src/Audio`: `AudioFilesBase` (scan/probe metadata in `.book_cache/meta.db`, positions/book_meta), `Decoder` (FFmpeg decode/seek/resample, one per worker), `AudioTranscriber` (Whisper + plain/detailed timestamped results).
- `include/reader/Storage`, `src/Storage`: `BookStore` with schema version 3 and forward migrations; shared WAL connection, busy timeout.
- `include/reader/Text`, `src/Text`: canonical text model (`text_documents`/`text_nodes`/`tokens`), normalizer, TXT/FB2/EPUB importer, FTS5 indexed search with snippets/paging.
- `include/reader/Sync`, `src/Sync`: structured transcripts, `AnchorStore`/`TranscriptStore`/`CoverageStore`, `SyncMap` interpolation, `Aligner`, `SyncService` (local window prediction/alignment, coverage, cache).
- `tools/demo/main.cpp` is a development demo harness (`reader_demo`, hardcoded default book/model paths); the product entry point is the Flutter app.

Implemented application services (`reader_app`, UI-agnostic, in `include/reader/App`, `src/App`):

- `JobScheduler`: bounded worker pool, P0–P4 priority queues, reserved foreground capacity, dedupe/replace, cooperative cancellation via `JobContext::checkpoint()`, `cancelMatching`, shutdown.
- `LibraryService`: global library registry DB (`books` table: dir, title, author, text source, added/opened timestamps).
- `BookSession`: opens BookStore + optional AudioFilesBase, exposes text/search/sync, persists text and audio positions, publishes `BookEvent`s.
- `TranscriberPool`/`Transcriber`: bounded Whisper context pool; pluggable factory (fake transcriber in tests).
- `SyncPipeline`: per-book on-demand sync jobs: chunk grid → coverage check → transcript cache → FFmpeg decode → transcribe → `SyncService::alignTranscript`; failure recorded per chunk; restart/cancel safe; `requestRange`/`requestAround`/`cancelAll`.
- `PlaybackController` + `AudioOutput`/`NullAudioOutput`: decode-ahead worker, async seek, state/position clock from output; real device output adapter still to be provided by the UI/platform layer. Playback speed control is not implemented yet.
- Tests: GoogleTest suites for Audio/Storage/Text/Sync and `AppTests` (scheduler priority/preemption/cancel/dedupe, library registry, book session persistence/events, sync pipeline cache/failure/cancellation, playback lifecycle).

Implemented C ABI (`reader_capi`, shared library in `src/Capi`, header `include/reader/capi/reader_capi.h`):

- Opaque `ReaderEngine*` / `ReaderBook*` handles; UTF-8 JSON strings owned by caller and freed with `reader_free()`; thread-local errors via `reader_last_error()`; ABI version query.
- Library registry, book open/close/info, text import/nodes/token lookup, FTS5 search, sync requests/snapshot/map/coverage, playback controls/state, persisted positions, job stats and polled event queue (`text_imported`, `sync_map_changed`, `position_changed`, `playback_state`).
- Playback currently uses `NullAudioOutput` (silent simulated real-time clock). Sync requests fail cleanly when `model_path` is empty.
- Dart FFI bindings and backend in `reader_ui/lib/native/`; `CapiTests` GoogleTest suite plus real FFI Flutter test in `reader_ui/test/native_backend_test.dart`.

Implemented Flutter UI vertical slice (`reader_ui/`, Material 3, `dart:ffi`):

- G0 shell: library shelf with add/edit/remove/refresh/open; reader view with virtualized paragraph/heading blocks and text-position restore; text file import dialog.
- G1 reading + playback: sync snapshot polling and active-sentence highlight, play/pause/stop/seek bar with elapsed/time-left and job/sync indicator, tap-in-paragraph text-to-audio mapping, periodic position persistence; debounced FTS5 search panel with snippets, paging, prefix/relevance toggles and hit-to-text+audio jump.
- Widget tests use an in-memory fake backend; FFI integration test runs the real shared library when built.
- Tooling status: Flutter 3.50.4 installed at `/home/alex/development/flutter`; `flutter test` and `flutter analyze` pass (a few style infos). GTK 3 development packages are installed and the Linux desktop build runs (`just gui`); Android SDK and a Mac/iOS toolchain are not installed. Real platform `AudioOutput`, playback speed control, chapters drawer, annotations/bookmarks/highlights, persons, statistics, settings, packaging and third-party license screen remain to be built.

See `docs/capi.md` and `docs/flutter-ui.md` for API/integration details and current limitations.

## 3. Target architecture

```
Flutter UI (Android / iOS / Windows / macOS / Linux, Dart widgets)
  │  intents + snapshots/events over dart:ffi
  ▼
reader_capi (implemented C ABI in src/Capi: handles, UTF-8 JSON/structs, event queue)
  │
  ▼
reader_app (C++20, UI-agnostic)
  ├─ LibraryService       global registry, book import/remove, recent books
  ├─ BookSession          opened text/search/sync, positions, events
  ├─ SyncPipeline         coverage → decode → transcribe(cache) → align → anchors
  ├─ PlaybackController   playback state/position, async seek, AudioOutput sink
  ├─ JobScheduler         P0–P4 priority, cancellation, reserved capacity
  ├─ (planned) SyncOrchestrator  focus-driven multi-book anchor planning/priorities
  │                       (formerly MultiBookCoordinator; see docs/SYNC_ORCHESTRATOR.md)
  └─ (planned) AnnotationService, StatsService, ImportService
          │
          ▼
reader_core (Audio, Storage, Text, Sync)
  │
  ▼
Per-book storage (`.book_cache/meta.db`, SQLite + FTS5)
  files, book_meta, text nodes/tokens, FTS5, transcripts, anchors, coverage,
  processing_state, schema migrations; plus global `library.db` for the shelf
```

Key boundary rules:

- The core (`reader_core`, storage, scheduling, search, sync) and `reader_app` must be UI-agnostic. UI only consumes snapshots/events and issues intents through `reader_capi`.
- UI thread never runs FFmpeg, Whisper, text parsing, full-text search over large result sets, or long SQLite transactions.
- `Decoder` remains single-threaded and owned per worker; `AudioTranscriber` remains non-thread-safe and is owned by one worker/context at a time (via `TranscriberPool`). `AudioFilesBase` may remain the shared thread-safe metadata facade.
- A shared `BookStore` owns schema/migrations and serializes writes; hot reads use in-memory snapshots or short SQLite reads. Do not spread raw SQL across UI and audio code.
- Heavy work is scheduled through `JobScheduler`; every persistent step checks coverage/cache first so cancellation/restart resumes without redoing work.

### UI stack and licensing decision

- **Flutter (BSD-3-Clause) for the UI, C++20 for everything else.** Flutter is free for Android, iOS, Windows, macOS and Linux, mobile-first, and integrates with the core through `dart:ffi` and a stable C ABI (`reader_capi`). Qt was rejected: Qt open source is LGPLv3 and free on desktop/Android with dynamic linking, but iOS is static-only and App Store distribution under LGPL effectively requires a commercial Qt license; the project must not depend on paid licenses.
- The project remains MIT. All Flutter/Dart dependencies chosen must be permissive (BSD/MIT/Apache-2.0); ship a third-party licenses/acknowledgements screen.
- **FFmpeg is LGPL-2.1+** (build without `--enable-gpl` and `--enable-nonfree`). Desktop/Android can link dynamically. iOS links statically, so shipping under LGPL requires publishing the exact FFmpeg source plus relinkable object files/build info for each release, or using platform decoders on iOS. Legal review is needed before App Store submission; this is a compliance obligation, not a payment.
- whisper.cpp is MIT; SQLite is public domain; spdlog is MIT.
- Delivery order: Android first, iOS via a Mac (friend has one), desktop later. Phones restrict background transcription by default (e.g. charging/idle only setting); desktop is the processing workhorse. Reading/search/playback stay instant on all platforms.
- Platform playback: implement `AudioOutput` with a native adapter (AAudio/CoreAudio/WASAPI/ALSA or a permissively licensed single-header backend) behind the existing interface; Flutter never decodes audio itself.

## 4. Text model and fast search

### 4.1 Import and canonical representation

Support pluggable text parsers; initial targets: plain text, EPUB, FB2 (confirm priorities). A book's text source is associated with its audio directory and stored in the same per-book cache.

Store structure rather than just one large string:

- `text_documents`: source format, content hash, import version/timestamp.
- `text_nodes`: chapter/heading/paragraph/sentence hierarchy with stable ordering, parent, display text, normalized text, and character offsets into canonical display text. Preserve original formatting for rendering; keep mapping from display offsets to normalized offsets.
- `tokens`: normalized tokens with `node_id`, token index, character span, and display span.

Normalization for matching/search must be shared by text import, search queries, and ASR hypotheses:

- Unicode normalization (NFC/NFKC as appropriate), case folding, punctuation/whitespace handling, configurable `ё → е` style folding for Cyrillic, consistent handling of numbers and hyphenated words.
- Keep display text untouched; all folding happens on a parallel normalized stream with offsets back to display positions.
- Version the normalization/tokenization algorithm so changing it can trigger incremental reindexing.

Import is incremental and atomic per batch: parse in the background, write nodes/tokens in chunks, build index in transactions, and publish a completed text version to readers. Re-importing unchanged content (same hash) is a no-op.

### 4.2 Search index

Do not implement search as `LIKE '%word%'` or a linear scan of text tokens. Use SQLite FTS5 (verify FTS5 is enabled in the Conan-provided SQLite; if not, enable it or fall back to an application-level inverted/trigram index):

- FTS5 table over normalized sentence/segment documents with `unicode61` tokenizer and external/content-linked row IDs pointing to `text_nodes`/segments.
- Prefix queries for search-as-you-type (`word*`), phrase queries, multi-token AND semantics, BM25 ranking (or simple document-order ranking for occurrence navigation).
- Store/maintain a token occurrence table for exact offsets and audio mapping, and use FTS5 `offsets()`/segment metadata to map a hit back to a token/character span.
- If substring (not just token-prefix) search or fuzzy matching is required later, add a trigram index or bounded edit-distance fallback rather than scanning text.
- Results are streamed/paged ordered by text position; clicking a hit jumps directly to its text location and requests audio alignment at that location. Search never waits on audio transcription.
- Keep the index updated incrementally as text changes; readers see a consistent committed version.

Performance targets to benchmark, not guess:

- Search-as-you-type for 100k–500k words: p95 UI-visible first page well under a frame budget's perceptual limit (target ≤ 20–50 ms on reference hardware), no full-book scan.
- Import/indexing happens off the UI thread; ordinary book opens load only the lightweight structure needed for the visible view.

## 5. Anchors and audio–text synchronization

### 5.1 Anchor model

An anchor maps an audio timestamp to a position in the canonical text with evidence and confidence:

- `anchor_id`, book ID (implicit if per-book DB), `audio_seconds`, text position (`node_id`, token index, character offset), `confidence`, `status` (`tentative`/`confirmed`/`rejected`), algorithm/model version, creation/update time.
- Nominal cadence: one anchor per ~60 seconds of audio, snapped to a stable token/sentence boundary near the target time. If the minute is silence/music/low speech, place at the nearest confidently matched speech boundary; allow denser anchors where confidence is low or after user jumps.
- Enforce monotonicity: text position and audio time must both increase across anchors. Conflicting candidates are rejected/re-aligned rather than corrupting the global map.

`SyncMap` is a sorted in-memory/DB-backed sequence of anchors with monotonic piecewise interpolation between neighbors (plus local token-rate estimate):

- `audioTime → textPosition`: binary search anchors, interpolate within the containing interval.
- `textPosition → audioTime`: inverse search/interpolation.
- Unprocessed regions are flagged; UI can show an approximate position immediately and refine silently as anchors are committed. Never block reading/playback on a missing anchor.

### 5.2 Structured transcription

Extend the transcription pipeline before alignment:

- Add a result structure with timestamped segments (and word timestamps where available) rather than only `std::string`: `{startSeconds, endSeconds, text, tokens/words}`.
- Preserve chunk start offset so text times are absolute book times.
- Cache transcripts by audio chunk identity/content hash + model + language + decoding options. Anchor remapping or algorithm changes must not re-run Whisper when the cached transcript is valid.
- Keep the existing string API or wrap it over the structured result to avoid breaking current tests/callers.
- For silent/no-speech chunks, record that result (VAD/energy gate where safe) so they are not retranscribed repeatedly.

### 5.3 Local, anchor-guided alignment algorithm

Every minute of audio is aligned against a small text neighborhood predicted from the previous anchor — never against the whole book by default.

1. **Predict expected text location.** Use the last confirmed anchor(s) before this audio window plus the recent measured speaking rate (tokens/second over nearby anchors, falling back to language/book average). Expected token = previous token + predicted token count for the audio delta.
2. **Choose a bounded search window.** Start with a window around the predicted token position sized from drift/uncertainty (e.g., base window covering several tens of seconds plus accumulated uncertainty). Use the text token index to locate candidate substrings/n-grams in that window; do not linearly scan the full book.
3. **Coarse candidate selection.** Find seed matches (rare tokens/n-grams/rolling hashes) or sliding candidate starts inside the window. If no seed exists, expand the window geometrically (2×) within the current chapter/region.
4. **Fine alignment.** Run a banded semi-global sequence alignment (banded Needleman–Wunsch/Smith–Waterman-style DP with normalized-token matching and ASR-tolerant costs: substitution/missing word/extra word/non-speech insertion). The band and candidate count are bounded by the predicted window. Use word-level timing when available to refine candidate timestamp.
5. **Create anchor.** Pick the best matched boundary near the 60-second target and derive timestamp/text offset. Compute confidence from matched-token fraction, alignment score margin over the next-best candidate, coverage, and consistency with previous/next anchors.
6. **Validate and commit.**
   - High confidence → `confirmed`, update `SyncMap`, notify UI.
   - Medium confidence → `tentative` only if monotonic; schedule a later confirmation pass if needed.
   - Low confidence → do not corrupt mapping; expand window/retry (possibly alternate transcript settings) or mark region unresolved and prioritize a different chunk/model. Only as a rare last resort, allow a chapter/global fallback search.
7. **Save coverage and retry state.** Record processed audio ranges, failed/unresolved ranges, transcript cache entries, and algorithm version so restart or reconfiguration does not redo all work.

Important edge cases handled explicitly:

- ASR errors, omitted filler words, punctuation/number differences, hyphenation, and text/audio edition mismatches (poor confidence, not bad anchors).
- Audio intros/outros/music and long silence (anchor at supported speech; track time gaps).
- User seek far away: reuse existing nearby anchors, otherwise enqueue high-priority transcription/alignment for the new location with a bounded local fallback; keep UI usable with an approximate map meanwhile.
- Anchor drift: re-estimate local token rate from confirmed anchors; low-confidence streaks trigger a bounded re-anchor rather than expanding globally on every chunk.

### 5.4 Anchor orchestration, priorities and module plan

Implemented through a single `SyncOrchestrator` application service (detailed in `docs/SYNC_ORCHESTRATOR.md`). It hides chunking, decoders, Whisper pools, alignment windows, coverage and job IDs behind a small GUI-facing API (`setFocus`, `requestSyncAt`/`requestSyncAroundAudio`, `progress`, coarse events).

New/confirming design requirements for this service:

- **Position-driven planning:** the current book/position (`Text` or `Audio` mode, plus explicit jump/"Recognize" requests) determines P0 focus, P1 prefetch ahead/behind, P2 current-book remainder, then P3 other unfinished library books when idle.
- **Sentence granularity:** anchors use nominal ~60 s cadence snapped to stable sentence boundaries; exact word timestamps are optional refinement evidence, not a requirement. Sentence/display boundary arrays make position↔sentence mapping a binary-search operation.
- **Known fuzzy area + binary search:** predicted text/audio windows come from the focus position and nearest anchors/local rate; alignment searches only a bounded sentence window and uses binary search on ordered anchor/sentence/token arrays instead of linear scans.
- **Coarse-to-fine:** jump/Recognize returns a local sentence-level anchor quickly; a sparse seed pass can give a whole-book overview before densifying gaps; continuous background preprocessing prefers sequential chunk ranges for throughput.
- **Capacity and continuation:** once foreground work is covered, background processing may use all remaining device capacity (with reserved UI/playback headroom and mobile power policy), persist results, and automatically continue with other library books; completed books need only page/sync-map reads afterwards.
- **Shared resources and invalidation:** one global `TranscriberPool` across books, one serialized anchor writer per book, contiguous decode reuse, and coverage validity tied to audio fingerprint/text version/algorithm+model so text vs. audio vs. algorithm changes invalidate only what is stale.

## 6. Background processing and prioritization

### 6.1 Job model

`JobScheduler` manages typed, cancelable jobs with checkpoints:

- Text: `ImportText`, `BuildSearchIndex`, `ReindexText`.
- Audio/sync: `TranscribeRange`, `AlignRange`, `ConfirmAnchors`, `RefreshBook`.
- Maintenance: cache compaction/retention, stale book refresh.
- Each job carries: book ID, target range/position, priority, creation time, cancellation token, generation/epoch, progress/checkpoint metadata.

Worker pools:

- CPU/Whisper workers (bounded; each owns a non-thread-safe `AudioTranscriber`/model context or reuses a pool instance safely).
- Decode/IO workers (FFmpeg decode per range, text parsing, file scans).
- Search/query work is normally a fast indexed call; heavy query/index tasks can use the general pool.
- Cap concurrency to hardware capacity minus reserved capacity for UI/playback (e.g., leave at least one core responsive; whisper concurrency bounded by memory/CPU budget). Do not create one model/thread per book.
- Batched SQLite writes through a single writer queue in short WAL transactions; cache hot anchors/text/index state in memory and avoid per-frame SQL queries (also replace hot-path O(N) duration/position scans with cached prefix sums).

### 6.2 Priority policy

Use per-book queues plus a global scheduler that compares effective priority, with aging to avoid starvation:

- **P0 — user-visible immediate:** align/transcribe the minute containing the current playhead or the text/search destination just requested; load/open the active book.
- **P1 — current book near playhead:** next/previous few minutes (prefetch ahead of playback, validate nearby ambiguous anchors). Cancel/replace stale P1 work when the user jumps.
- **P2 — current book remainder:** background fill of the whole current book, in reading order/outward from the current position.
- **P3 — other books with recent/opened state:** use only capacity left after the current book's P0–P2 demand; bound or throttle per-book jobs so no other book monopolizes workers.
- **P4 — maintenance:** reindex, compaction, cleanup.

Additional rules:

- When the user seeks/jumps, cancel or checkpoint lower-priority work outside the new window; debounce rapid scrubbing so worker churn does not occur on every intermediate position.
- Cooperative cancellation at safe checkpoints (between chunks/segments/batches), never leaving half-written DB transactions; completed chunks remain cached.
- Scheduler is stateful enough to resume after restart from stored coverage/anchors/transcripts; avoid depending on in-memory-only job queues.
- Prefer low-latency small tasks for P0 and larger batched tasks for idle/other-book work so foreground requests preempt quickly.
- `SyncOrchestrator` owns the policy: the active focused book gets P0–P2; when its nearby work and remainder are done, P3 other books continue automatically (fair per-book batches, skipped when policy disables background processing). Background work can saturate all non-reserved workers/transcriber contexts; per-book commits stay serialized and the global transcriber pool caps memory across books.

### 6.3 Perceived-latency contract

- Book open: render text from stored text/index immediately; load anchors in the visible region; if absent, enqueue P0 for the visible audio window.
- Playback/reading: prefetch anchors ahead of the playhead; UI highlights based on the current `SyncMap`. New anchors update the view through diffable events without resetting scroll/playback.
- Search jump: show text result immediately; map target text to nearest/best-estimate audio time; enqueue P0 alignment/transcription for that destination.
- Multi-book: switching books instantly reprioritizes; the new book gets P0, the old book's queued nearby work drops to P2/P3 and can resume from checkpoints later.
- Error path: failed/lowness jobs never block UI; expose non-intrusive status/retry state and log diagnostics.

## 7. Storage and schema evolution

Per-book `.book_cache/meta.db` already exists; extend it rather than creating a parallel uncoordinated database unless profiling shows a reason to split.

- Add schema migrations (`PRAGMA user_version` or a migrations table); `prepare()`/store open must migrate forward safely and keep existing `files`/`book_meta` data.
- Proposed new tables: `text_documents`, `text_nodes`, `tokens`, FTS5 virtual table(s), `transcripts`/chunk cache, `anchors`, `coverage`/`processing_state`, and optional book-level settings.
- Indexes: anchors by `(book_id/implicit, audio_seconds)` and text position; tokens/nodes ordered by position; FTS5 row mapping.
- Store algorithm/model/normalization versions so stale derived data can be detected and rebuilt incrementally.
- WAL + `busy_timeout`, one writer, snapshot reads; avoid holding locks during Whisper/FFmpeg work.
- Store audio fingerprint and text content hash/version alongside coverage/anchor validity (using `processing_state`/coverage metadata) so text reimport invalidates anchors while keeping cached transcripts, and audio changes invalidate affected chunks.
- Library-wide state (list of known books, paths, recent books/positions) needs a small application-level registry (either a global DB/config or explicit library folder scanning). Keep per-book data self-contained in `.book_cache/`.

Planned GUI-facing tables (add via next per-book migration; keep data per book):
- `bookmarks` (node/token/char offset, label, created_at), `highlights` (start/end offsets, color, note, created_at), optional `entities` (persons/places mentions) later.
- `reading_sessions` (start/end time, mode text/audio, tokens read, seconds listened) to derive books/year, hours, streaks and reading speed.
- Global `library.db` already stores the shelf (`books`: dir, title, author, text source, timestamps); recent positions remain in each book's `book_meta`.

## 8. Performance engineering plan

Performance is a requirement, so every major milestone includes measurement before optimization:

- Build repeatable benchmarks for: book scan/import, tokenization/FTS indexing, search latency (hot/cold, prefix/phrase), decode throughput, whisper transcription, anchor alignment, scheduler responsiveness/preemption, restart recovery.
- Use fixed synthetic + small real fixtures; measure p50/p95 and CPU/memory; compare against the baseline from the previous milestone; do not accept obvious regressions.
- Main optimization levers:
  - Never re-decode/re-transcribe cached chunks; key transcript cache by content hash + model/language/options; reuse transcripts on alignment-only changes.
  - Decode only requested audio ranges; avoid full-book decoding/prefetch; reuse sequential decoder state within a worker where safe.
  - Bound Whisper work (30–60 s chunks, model/language cached per worker, skip silence, limit concurrent contexts by memory), and keep model loading off the UI thread.
  - Use sentence-level anchors and binary-search anchor/sentence/token index arrays; build alignment windows from the focus position/nearest anchors instead of scanning books.
  - Use coarse-to-fine anchor passes for fast jump responsiveness; saturate non-reserved workers for background processing and continue automatically across library books.
  - Use SQLite FTS5/inverted indexes, batched inserts, transactions, and prepared statements; eliminate linear scans and per-frame queries.
  - Keep hot immutable snapshots (anchor map, visible text range, sentence offsets, prefix sums) in memory; update via batched events.
  - Avoid copying large sample buffers; convert directly into target Whisper format; deduplicate jobs/ranges.
  - Respect memory/CPU budgets across multiple books; idle work must yield immediately to foreground work.
- Verify with sanitizers (ASan/UBSan/TSan) and concurrency stress tests; profile representative workloads before adding micro-optimizations.

## 9. Implementation milestones

### Phase 0 — Foundations and guardrails

- Define core interfaces/types: `BookStore` with migrations, `TextDocument`/token model, structured transcript/segment result, `Anchor`/`SyncMap`, job/priority/scheduler contracts, UI-facing events.
- Refactor storage ownership so background workers can read/write safely without exposing `AudioFilesBase::Impl` or blocking the UI.
- Add benchmark harness and performance logging; verify FTS5 availability in CI/build.
- Exit: existing audio tests pass unchanged; migration from current schema works on an existing `.book_cache/meta.db`; scheduler skeleton can run/cancel/checkpoint jobs.

### Phase 1 — Text ingestion and fast search

- Implement text parsers (initial formats agreed with product owner), canonical nodes/sentences/tokens, display↔normalized offset mapping, normalization versioning.
- Implement incremental import and FTS5 index build/update; search API with word/phrase/prefix queries, snippets, occurrence navigation, and result→text jump data.
- Tests: Unicode/Cyrillic normalization, tokenization edge cases, phrase/prefix semantics, incremental reimport, index/search latency benchmark, malformed/unsupported files.
- Exit: import/index is background and incremental; search on large test book meets latency budget without brute-force scans; text is usable before audio alignment exists.

### Phase 2 — Structured transcription and anchor engine

- Extend `AudioTranscriber`/pipeline for timestamped segments/tokens and cacheable transcript results; keep compatibility wrappers.
- Implement token normalization for ASR, local-window prediction, candidate retrieval, banded alignment, confidence scoring, monotonic validation, transcript/anchor persistence, and `SyncMap` interpolation.
- Implement coverage/checkpoint state and selective invalidation by algorithm/model version.
- Tests: synthetic aligned sequences with substitutions/insertions/deletions/noise, missing/extra audio, silence/intro, drift, duplicate text, low-confidence fallback, monotonicity; optional real-audio fixture test outside hard CI dependency on a model.
- Exit: anchors generated every nominal minute around a requested position with high confidence on reference fixtures; alignment does not scan the full book in the common case; restart resumes without redoing cached chunks.

### Phase 3 — Background scheduler, multi-book, and sync service [In progress]

Done: `JobScheduler` (priority, cancellation, dedupe, reserved capacity), `LibraryService`, `BookSession`, `TranscriberPool`, `SyncPipeline`, `PlaybackController` with `AudioOutput` abstraction; `SyncOrchestrator` (see `docs/SYNC_ORCHESTRATOR.md`: focus-driven P0/P1/P2/P3 planning, sentence-granular anchors with binary-search lookups, coarse-to-fine jumps, full-capacity background saturation, automatic library continuation, shared transcriber pool, per-book serialized commits, cancel/pause) wired through `reader_capi` and Flutter (progress/events, focus reporting, "Synchronize here", compatibility wrappers); tests in `tests/App`, `tests/Capi` and real-FFI/widget Flutter tests.

Remaining:
- Mobile/platform idle gating for background sync: core/CAPI support is in place (`gateBackgroundOnPower` config, `reader_engine_set_platform_power_state` / `reader_engine_power_state_json`, Dart bindings; on battery P2/P3 run only while idle, low-power mode disables them, P0/P1 stay ungated). Remaining: native platform adapters/Flutter plugin to report battery/idle/low-power callbacks and a settings UI.
- Background import orchestration (audio prepare/scans, text import/index jobs).
- Real platform `AudioOutput` implementations per OS (currently `NullAudioOutput`); playback speed control.
- Tests/benchmarks: end-to-end priority/preemption with the pipeline, concurrent workers + TSan, multi-book resource sharing, service-level latency/throughput/restart assertions.

Exit: navigation does not wait on background work; current book work wins over other-book work; idle capacity is used across books; no lost/corrupt state under restarts.

### Phase 4 — Flutter application interface [G0/G1 base implemented]

Status: `reader_ui/` implements the G0 shell (shelf, add/edit/remove, reader view with virtualized blocks, text import) and G1 base (sync sentence highlight, play/pause/stop/seek bar, tap-to-seek mapping, position persistence, polling events/job status, FTS5 search panel with jump-to-hit, orchestrator-backed sync progress indicator and "Synchronize here" action). Widget tests and a real FFI test pass. Linux/Android/iOS device builds and real audio output are still pending toolchain/platform work.

Vertical slice first (G0/G1), then grow without rewriting the core:

- G0 shell: Flutter app (`reader_ui/`), library shelf backed by `LibraryService`, import flow, reader view with chapter/paragraph virtualization and theme/font controls; talks to C++ only through `reader_capi`.
- G1 reading + playback: text rendering from `BookSession`, highlight current sentence from `SyncMap`, click text → seek audio and seek audio → follow text, play/pause/seek/rate, visible syncing indicator that refines silently; sync jobs requested on demand through `SyncOrchestrator` (compatibility wrappers over `SyncPipeline` remain). Remaining: real audio output, playback rate, seek-audio → follow-text conformance glitches/refinement UX polish, font controls.
- G2 navigation/search: debounced search panel with FTS5 snippets/paging, jump to hit in text and audio (P0 alignment at destination), chapters drawer, time left in chapter/book, keyboard/touch navigation.
- G3 annotations/stats: bookmarks, highlights, notes, person/entity markers; reading sessions, books per year (text vs audio), hours per year, streak days, reading speed. Store per-book annotations/sessions and derive aggregates; time-left uses remaining tokens / measured reading speed or remaining audio / playback rate.
- G4 mobile & polish: responsive phone/tablet/desktop layouts, touch gestures, background audio/playback notifications, settings (model path, language, CPU/background limits, mobile sync policy), packaging via Flutter (Android first, iOS next, desktop after).
- G5 hardening: Flutter/engine profiling, large-book memory/virtualization tuning, sanitizer runs, crash recovery, migration tests, accessibility.

Exit: interactive flows above work without visible delays; large-book scrolling and search remain responsive; UX validates that sync refinement is unnoticeable.

### Phase 5 — Optimization and hardening

- Profile end-to-end on representative multi-book workloads; tune chunk sizes, worker/model limits, cache retention, DB batching, and hot-path memory usage.
- Run sanitizers, failure injection (corrupt/cache-missing files, model missing, permission errors, interrupted writes), migration tests, and benchmark regression suite.
- Package/build documentation and update `docs/`/`README`/`AGENTS.md` for the new architecture.
- Exit: benchmark targets met, no known data-loss/race issues, clean rebuild/upgrade from old cache format, documented operational limits.

## 10. Testing strategy

- Unit tests: normalization/tokenization, offset mapping, FTS query semantics, transcript cache keys, alignment scoring/tie-breaking, `SyncMap` interpolation/monotonicity, scheduler priority/cancellation.
- Property/fuzz-style tests: arbitrary token sequences with edit/noise injection for alignment; malformed text input; invalid anchors; concurrent DB readers/writer.
- Integration tests: mock Whisper for deterministic transcription/anchor tests; small committed audio/text fixtures for decode→align flow where feasible; no network/model download required in default CI.
- Performance tests/benchmarks separate from correctness CI; track metrics and compare thresholds.
- Sanitizer builds (ASan/UBSan/TSan) for concurrency-sensitive scheduler/storage work.

## 11. Risks and open decisions

- **UI stack / licensing:** Flutter + C++ core chosen (BSD-3, free on all targets); Qt rejected for iOS commercial-licensing reasons. Flutter SDK 3.50.4 is installed at `/home/alex/development/flutter`; keep all UI dependencies permissive. Linux desktop builds need GTK 3 development packages (installed here); Android needs the Android SDK; iOS needs a macOS/Xcode machine.
- **FFmpeg LGPL on iOS:** static linking in the App Store requires source + relinkable object-file publication or platform decoders; resolve before iOS release.
- **Mobile background processing:** Android/iOS limit long-running background CPU/Whisper work; define charging/idle policy and expect phones to rely on cached/desktop-preprocessed sync.
- **Supported text formats/DRM:** confirm initial formats (TXT/EPUB/FB2) and whether any DRM/encrypted input is out of scope.
- **FTS5 availability:** verified — Conan `sqlite3` is configured with `enable_fts5=True` and indexed search tests pass.
- **Alignment quality vs. text/audio mismatch:** real audiobooks may have intros, abridged text, or different editions; confidence/fallback/manual correction behavior must be defined.
- **Playback output on mobile/desktop:** current `NullAudioOutput` only simulates timing; real `AudioOutput` adapters and mobile background playback policies are not yet implemented, and sync speed control is absent.
- **Whisper cost/memory:** model choice, quantization, CPU/GPU support, and concurrency cap need measurement; must not assume unlimited parallel transcription.
- **Anchor cadence definition:** fixed 60 s audio intervals with sentence/token snapping; confirm whether dense anchors for difficult passages and exact storage/UI semantics are acceptable.
- **Multi-book policy:** how many books to preprocess while idle, and whether to expose a user setting for background processing/CPU/disk limits.
- **Language support:** initial normalization/alignment assumptions for Cyrillic/Latin; add language-specific tokenizers/phonetic rules only if measurements show a need.
