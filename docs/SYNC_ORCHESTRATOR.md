# Sync Orchestrator — Module Plan

## 1. Purpose

`SyncOrchestrator` is the `reader_app` service that turns text, audio and anchor state into useful background work without exposing scheduling, chunks, Whisper, decoding, SQLite or alignment to the UI.

It owns the cross-book policy:

- Which book/range should be synchronized next.
- How work is prioritized around the user's current reading/listening position.
- When to prefetch ahead, refine nearby anchors, or process the rest of the book at full device capacity.
- When to continue preprocessing other library books with spare capacity.
- How to remain restart-safe, cancellable and responsive while doing all of the above.

It is intentionally **not** a UI controller, player, text indexer or renderer. `BookSession` keeps exposing text/search/sync-map/positions/playback; the orchestrator schedules and coordinates the background synchronization work for those sessions.

The module replaces the previously planned `MultiBookCoordinator` and is documented here as the implementation plan for Phase 3.

## 2. Design goals

- **Simple GUI-facing API:** callers report *what the user is doing* (book, position, mode, play/pause, "sync now") and read *coarse progress/state*. No `JobId`, chunk index, transcriber pool, coverage record or `Decoder` leaks into the API.
- **Position-first priority:** work around the current page/sentence/playhead always wins over full-book or other-book work.
- **Fast first result, then refinement:** jumping to the middle and pressing Synchronize must produce a useful local anchor quickly; full-book metadata arrives progressively and is persisted.
- **Sentence-level, not word-second-level:** anchors are generated and consumed at sentence granularity (minute cadence, snapped to sentences). Exact per-word timing is optional refinement evidence, not a requirement.
- **Use available capacity when background processing:** once the foreground window is covered, the active book and then other books use the remaining CPU/transcription capacity, while preserving UI/playback headroom and platform power policy.
- **Resume without redoing work:** coverage, transcripts, anchors and failure state are persistent; restart/algorithm/model changes invalidate only what is actually stale.

## 3. Public API (conceptual header)

Target location: `include/reader/App/SyncOrchestrator.hpp` (implementation in `src/App/SyncOrchestrator.cpp`).

The API is deliberately small. Exact type placement can reuse `TextPosition`, `SyncPipeline::Config`, and `JobScheduler` internally, but those details are hidden from callers of this class.

```cpp
/// Stable book identifier (normalized book directory, matching JobScheduler/BookSession).
using BookId = std::string;

enum class ReadingMode : std::uint8_t {
    Text,   // user is reading; text position is authoritative
    Audio,  // user is listening; audio position is authoritative
};

enum class SyncState : std::uint8_t {
    Unavailable, // book has no usable text or audio
    Idle,        // not complete, no work currently scheduled
    Working,     // work is pending/running
    Complete,    // every audio range covered for the current text/algorithm/model
    Degraded,    // some ranges failed/unresolved and remain retryable
};

struct Focus {
    BookId book;
    ReadingMode mode = ReadingMode::Text;
    TextPosition textPosition;      // used in Text mode
    double audioSeconds = 0.0;      // used in Audio mode
    bool playing = false;
    double playbackRate = 1.0;
};

struct SyncProgress {
    SyncState state = SyncState::Unavailable;
    double coveredSeconds = 0.0;
    double totalSeconds = 0.0;
    double fraction = 0.0;          // 0..1, safe to show as a progress bar
    bool complete = false;
    int pendingJobs = 0;            // informational, may be approximate
};

struct OrchestratorConfig {
    SyncPipeline::Config sync;      // model, language, chunk size, alignment settings

    std::size_t workerCount = 0;        // 0 = hardware minus UI headroom
    std::size_t maxTranscribers = 0;    // shared global pool; 0 = safe default
    double prefetchAheadSeconds = 180.0;
    double prefetchBehindSeconds = 30.0;
    double focusWindowSeconds = 90.0;
    double idleBatchSeconds = 300.0;
    bool processOtherBooksWhenIdle = true;
    double positionDebounceMs = 400.0;
    // Platform policy may additionally gate heavy work (e.g. charging/idle on mobile).
};

struct OrchestratorEvent {
    enum class Type : std::uint8_t {
        Progress,
        BookCompleted,
        BookDegraded,
        AnchorMapUpdated, // throttled notification; UI may also use BookSession events
    };
    Type type = Type::Progress;
    BookId book;
    SyncProgress progress;
};

class SyncOrchestrator {
  public:
    using TranscriberFactory = SyncPipeline::TranscriberFactory;
    using Listener = std::function<void(const OrchestratorEvent&)>;

    SyncOrchestrator(JobScheduler& scheduler, OrchestratorConfig config,
                     TranscriberFactory transcriberFactory);
    ~SyncOrchestrator();

    SyncOrchestrator(const SyncOrchestrator&) = delete;
    SyncOrchestrator& operator=(const SyncOrchestrator&) = delete;

    // ---- Book lifecycle -------------------------------------------------

    /// Registers an already-prepared BookSession (orchestrator owns no UI state).
    void attachBook(const BookId& book, BookSession& session);
    void detachBook(const BookId& book);

    /// Call after text/audio preparation changes and before relying on progress.
    void refreshBook(const BookId& book);

    void setBackgroundProcessing(bool enabled);

    // ---- User intent (cheap, non-blocking, thread-safe) ------------------

    /// Current user location/mode. Coalesces rapid page turns/seeks internally.
    void setFocus(const Focus& focus);

    /// Clears focus (e.g. no book open). Other-book work may continue if enabled.
    void clearFocus();

    /// Explicit destination request: jump, search hit, "Synchronize"/"Recognize".
    /// Immediately prioritizes this text destination without waiting for full book work.
    void requestSyncAt(const BookId& book, const TextPosition& position);

    /// Explicit audio destination request (seek/play from timestamp).
    void requestSyncAroundAudio(const BookId& book, double audioSeconds);

    // ---- Status ---------------------------------------------------------

    SyncProgress progress(const BookId& book) const;
    bool isCovered(const BookId& book, double startSeconds, double endSeconds) const;
    std::vector<BookId> unfinishedBooks() const;

    // ---- Events ---------------------------------------------------------

    int subscribe(Listener listener);
    void unsubscribe(int listenerId);

    /// Cancels all orchestrator work and joins/cancels internal jobs.
    void shutdown();
};
```

### API contract

- All methods are thread-safe and non-blocking for heavy work; they only update state, inspect cached metadata, or submit/cancel jobs.
- Listeners run on an internal/worker thread and must marshal to the UI thread; event delivery is coalesced/throttled (progress at most a few dozen times per second per book, completion once).
- `setFocus` is idempotent and cheap to call on every page turn/position tick. Internally it debounces moves smaller than a sentence/chunk boundary so normal reading does not churn jobs.
- `requestSyncAt`/`requestSyncAroundAudio` are explicit boosts (e.g. the GUI's Synchronize button or search jump) and bypass position debounce.
- `attachBook` does not import text or probe audio; the caller prepares `BookSession` as today, then calls `refreshBook`. Subscribing to existing `BookSession` events (`TextImported`, `SyncMapChanged`, positions) can trigger internal replanning in addition to `refreshBook`.
- The UI still reads the actual `SyncMap` from `BookSession`/`SyncService`. The orchestrator manages *work and coarse readiness*; it does not hide anchor map interpolation or text/search APIs.

### Typical GUI usage

```cpp
orchestrator.attachBook(bookDir, session);

// Book opened; user starts at first page.
orchestrator.setFocus({.book = bookDir, .mode = ReadingMode::Text,
                       .textPosition = firstPagePosition});

// Page turn / playhead update (can be called frequently).
orchestrator.setFocus({.book = bookDir, .mode = ReadingMode::Audio,
                       .audioSeconds = position, .playing = true});

// User jumped to the middle and pressed Synchronize, or pressed Recognize
// after reading for five minutes.
orchestrator.requestSyncAt(bookDir, currentTextPosition);

// UI shows progress from events / progress(); anchors arrive via BookSession.
```

## 4. Internal architecture

```
SyncOrchestrator (facade, thread-safe, simple API)
 ├─ FocusTracker          current book/mode/position, debounce, direction/rate estimate
 ├─ BookRegistry          BookId → { BookSession*, executor, cached coverage/anchor summary,
 │                                    current plan, in-flight work keys }
 ├─ SyncPlanner           pure policy: focus + coverage + anchors + policy → desired WorkItems
 ├─ Dispatcher            diffs desired WorkItems vs submitted jobs; replaces/cancels via JobScheduler
 ├─ ResourcePolicy        shared TranscriberPool, worker/reserved headroom, idle/battery gating
 └─ ProgressTracker/EventBus  coverage aggregation, throttled events, completion state
```

Key implementation rules:

- **Planner is pure/deterministic.** Given inputs (`Focus`, per-book metadata, coverage, anchor timestamps, config), it produces a sorted list of desired work items: `{book, audioStart, audioEnd, priority, stage, reason, dedupeKey}`. This makes priority logic unit-testable without threads or audio.
- **Executor stays per book.** Each attached book has one execution binding to its `BookSession` and `SyncService`; it runs one chunk/range job at a time through `SyncPipeline`-style decode → transcript cache → Whisper → align → persist. All books share one global `TranscriberPool`, not one pool per book.
- **One writer per book.** Chunk alignment may be prepared in parallel, but anchor insertion/coverage updates for a book are committed serially and monotonicity-checked against the latest anchors. This prevents out-of-order commits from creating holes or rejected anchors.
- **Persistent truth, in-memory plan.** Durable state remains coverage/transcripts/anchors in `.book_cache/meta.db`. The in-memory plan is a cache; on restart or `refreshBook`, the planner rebuilds it from persisted coverage and saved position.

### Required refactors of existing components

- Make `TranscriberPool` injectable/shared instead of creating one inside every `SyncPipeline`; the orchestrator owns the global pool and passes leases to jobs.
- Expose a single-range/single-chunk execution entry (or make `SyncPipeline` a thin per-book executor) so the orchestrator controls granularity, dedupe and priority rather than each pipeline owning its own queue policy.
- Add a lightweight sentence/anchor index helper over `TextStore`/`SyncService` for binary-search lookups and sentence snapping; cache immutable snapshots in memory and invalidate on text/anchor changes.
- Add coverage/invalidation fields so one change does not invalidate unrelated cached work (see §7).

## 5. Work planning and priority policy

### 5.1 Work units

Internally work is expressed as audio ranges snapped to chunk boundaries:

- **Focus job (P0):** one chunk (or the small set of chunks overlapping the target sentence/window) around the current playhead or requested destination. Small enough to return the first useful anchor quickly and to checkpoint between chunks.
- **Prefetch job (P1):** the upcoming prefetch window ahead of the user, plus a small window behind for back-seeks. Job size is a few chunks; split if long.
- **Book remainder (P2):** the rest of the focused book, processed from the current position outward/forward in reading order in batches. Batches use larger ranges for throughput and check cancellation between chunks.
- **Other books (P3):** unfinished books with text+audio, fair round-robin one batch per book, only when the active book has no P0–P2 work (or spare capacity remains under `JobScheduler`'s reserved-foreground capacity).
- **Maintenance (P4):** cache cleanup, retry housekeeping, retention.

### 5.2 Priority transitions and preemption

- On `setFocus`/jump: cancel or replace stale P0/P1 work outside the new window immediately; lower the old book's pending work to P3 if it remains open; keep completed/cached chunks.
- On normal page turn/playback: extend prefetch only when the position crosses a sentence/chunk threshold; debounce rapid updates (e.g. scrubbing).
- Explicit `requestSyncAt`/`requestSyncAroundAudio`: place the destination immediately at P0 even if the book is not focused. If a lower-priority job covers overlapping chunks, the higher-priority request replaces/cancels the pending duplicate via dedupe key.
- When the focused book has no P0–P2 work, the orchestrator continues automatically with unfinished books (P3) if enabled. Switching back instantly promotes the new book and demotes/pauses the old work.
- Never block: UI reads current text/map while jobs run. The approximate position is always available from existing anchors/estimates; anchors refine it silently.

### 5.3 Restart and completion

- `progress()` is derived from persisted coverage for the current algorithm/model/text version, so it survives restarts and is accurate after `attachBook`.
- On startup, the orchestrator rebuilds missing work from coverage + saved focus/position; it does not need a persisted in-memory job queue.
- A chunk with `Processed` coverage or cached terminal no-speech result is never reprocessed. Failed/unresolved ranges are retried with bounded attempts and backoff, and are visible as `Degraded` rather than blocking completion forever.
- When the focused book completes, it emits `BookCompleted` and continues with other books if enabled. If all attached books are complete, the workers idle.

## 6. Optimization design

These optimizations are part of the module requirements, not post-fix ideas.

### 6.1 Always use the known fuzzy area

- In **Audio mode**, map the current audio time through `SyncMap` to a text position using anchor + local rate prediction. The predicted text window is the known fuzzy area; alignment searches only that bounded neighborhood.
- In **Text mode**, map the current text position through the nearest confirmed anchors (or the text-fraction estimate before anchors exist) to an expected audio time, then request the chunks in that small window.
- If there is no nearby anchor, use the approximate linear estimate (`textToken / totalTokens × audioDuration`) and a sentence-bounded text window; request P0 chunks there first, expanding geometrically only if confidence stays low. Never default to a whole-book search on a jump.
- Keep accumulated uncertainty/local speaking rate from nearby confirmed anchors; the window grows with distance/time since the last confirmed anchor rather than always using a fixed large radius.

### 6.2 Binary search everywhere on ordered index arrays

- Anchors are stored in ordered arrays by audio time and global text position; `audio → text` and `text → audio` lookups use binary search (`lower_bound`/upper bounds), never linear scans.
- Precompute/load sentence (and paragraph/chapter) boundary arrays with cumulative token/display offsets. Map `TextPosition ↔ sentence ↔ page/block` with binary search over cumulative offsets.
- Candidate text tokens for a chunk are fetched by range (`tokensInRange`) around the predicted global token; locate the start/end with binary search on sentence token boundaries instead of scanning the book.
- Locate target chunks from a time range by `floor/ceil(t / chunkSeconds)`; dedupe/diff desired work keys in ordered maps/sets.
- Cache immutable anchor and sentence index snapshots in memory in the orchestrator/session; update/invalidate them on committed anchor changes.

### 6.3 Sentence granularity instead of exact word seconds

- Anchors target nominal minute cadence but snap to a stable sentence boundary; the stored anchor points to the sentence/node position and uses the matched sentence timestamp (interpolated from transcript tokens).
- `SyncMap` interpolation and UI highlighting operate on sentences/pages. Exact word timestamps from Whisper are used as evidence for selecting the best sentence/timestamp, not as a requirement for every word.
- Alignment units are sentence/paragraph-bounded text windows; transcript tokens are matched inside that window with banded DP. This reduces search area, makes duplicate-phrase tie-breaking more stable with neighboring anchors, and allows a quick P0 answer without refining every word.

### 6.4 Coarse-to-fine anchors

- **Immediate local answer:** for a jump or explicit sync, produce a P0 anchor at the destination window first (sentence-level, local alignment).
- **Whole-book overview:** when a book needs a useful map everywhere before a full pass, run a sparse seed pass (e.g. one small window every few minutes) and snap to sentences, then densify the gaps locally around focus/visited regions. Sparse anchors bound uncertainty for later chunks.
- **Sequential fill for full preprocessing:** for uninterrupted background processing, decode/transcribe/align contiguous chunks in order so the anchor chain/rate stays accurate and FFmpeg/Whisper overhead is minimized.
- The planner picks sparse vs sequential behavior based on whether the user is navigating a new region or the book is idle/background work.

### 6.5 Use all available device capacity, then continue in the library

- Resource policy computes worker/concurrency limits from hardware and config, reserving a foreground slot/core for UI/playback; with no foreground contention, background jobs may use all remaining workers and all whitelisted transcriber contexts.
- Once the focused book's P0–P1 window and P2 remainder are handled, spare capacity automatically moves to P3 other books (most recently opened/partially processed first, fair per book), instead of leaving workers idle.
- On constrained/mobile platforms, a platform policy can gate P2/P3 heavy processing to charging/idle or a user setting. The API/state remains the same; progress simply stays `Idle`/`Working` accordingly.
- Heavy jobs are batched for throughput, but P0 jobs stay small (one chunk/short range) so they can preempt and finish quickly. Cancellation is checked between chunks and inside alignment loops.

### 6.6 Shared resources, caching and invalidation

- One global `TranscriberPool` across all books bounds memory/model contexts; a book can never multiply model memory by opening/processing in parallel.
- Transcript cache keys stay `(audio chunk content hash, model, language, optionsHash)`. Alignment-only changes (algorithm version, window/threshold tuning) reuse cached transcripts and re-run only alignment.
- Coverage/anchors include model/algorithm version and text fingerprint (new metadata where missing):
  - Audio changed → invalidate chunk hashes/transcripts/anchors for affected chunks.
  - Text changed/reimported → invalidate anchors/text-dependent coverage but keep transcripts for unchanged audio so realignment is fast.
  - Model/language/options changed → select matching transcript cache; recompute only missing transcripts.
- Skip silence/music via a cheap energy/VAD gate before Whisper; persist a terminal no-speech transcript/coverage so silent chunks are never retried repeatedly.
- Decode contiguous missing chunks sequentially within a job; reuse the `Decoder` for the range instead of reopening/seeking per chunk. Mark coverage only after alignment/transcript persistence succeeds.
- Suppress duplicate requests with stable work keys and dedupe in both the planner and `JobScheduler`; never queue the same chunk at two priorities at once.

## 7. Persistence and invalidation model

Existing per-book tables remain the source of truth:

- `anchors` — sentence/token positions, audio seconds, status/confidence, algorithm/model version.
- `transcripts` — content/model/language/options-keyed cache.
- `coverage` — processed/failed/unresolved audio ranges with algorithm/model version and error info.
- `processing_state` — book-level bookkeeping (via `CoverageStore::state` or a small migration): audio fingerprint, text content hash/version used for sync, last retry/backoff times, background-processing enabled/notes.

Additions needed for orchestration correctness:

- Include text fingerprint/content hash (or document version) in coverage/anchor validity checks so reimporting text does not leave anchors pointing at stale positions.
- Add a lightweight way to summarize coverage per chunk/range without scanning huge histories (query/index or in-memory rollup).
- Keep all writes transactional/batched through the book's single writer; never hold DB locks during decode/transcribe/alignment.

## 8. Failure handling and edge cases

- **No text or no audio:** `SyncState::Unavailable`, no jobs. `refreshBook` transitions back when content arrives.
- **Failed chunk:** record `Failed`/`Unresolved` coverage with error; retry with bounded backoff/attempt cap; do not block other chunks or other books. Expose `Degraded` progress.
- **Low-confidence local alignment:** expand window geometrically up to a limit; try neighbor/coarse anchors; only rare bounded fallback beyond chapter/window. Never corrupt the monotonic map with a weak anchor.
- **Intro/outro/music/silence:** no-speech/chunk coverage; anchors placed at supported speech boundaries; gaps remain explicitly uncovered/estimated.
- **Duplicate phrases/text:** candidate margin + neighboring anchor consistency/rate and sequential continuity break ties.
- **Rapid scrubbing/jumps:** cancellation at checkpoints, debounce, pending replacements; completed cached work is kept.
- **Book switch/close:** `detachBook`/focus change cancels that book's pending/running jobs safely; closing the `BookSession` requires detaching first.
- **Corrupt cache/DB or missing model:** per-book failure is isolated; progress reports degraded/failed with a reason; no crash or UI block.

## 9. Integration with C ABI and Flutter

`reader_capi` remains a thin adapter over `SyncOrchestrator` + `BookSession`:

- On book open, create/prepare `BookSession` and `attachBook` to the engine's orchestrator.
- Replace direct `reader_book_request_sync_*` pipeline calls with orchestrator intents (`setFocus`, `requestSyncAt`, `requestSyncAroundAudio`) and expose progress/state JSON plus events (`sync_progress`, `book_completed`, `book_degraded`).
- On playback/text position changes, call `setFocus`/report position automatically; GUI "Synchronize"/"Recognize" buttons call `requestSyncAt`/`requestSyncAroundAudio`.
- Keep existing sync-map/coverage/book-info queries backed by `BookSession`/`SyncService`; existing CAPI functions can remain as compatibility wrappers over the orchestrator.
- Flutter UI only needs: current book/position, `SyncProgress` indicator, per-book status on the shelf, and existing `SyncMap` snapshot/highlight updates.

Implemented status: `ReaderEngine` owns one `SyncOrchestrator` + shared `TranscriberPool`; books attach on open and detach on close. Empty `model_path` keeps progress/events available, disables background processing, makes focus setters safe no-ops and fails explicit sync intents cleanly. `reader_book_cancel_sync` pauses per-book planning until the next focus/request/refresh. The Flutter reader polls `reader_book_sync_progress_json`, shows the syncing/degraded/complete state in the playback bar, reports focus automatically, and exposes a "Synchronize here" toolbar action.

## 10. Testing and benchmarks

### Unit / component tests

- `SyncPlanner`: priority ordering for focus P0, prefetch P1, active remainder P2, other books P3; dedupe/replacement; no work for complete/unavailable books; fair multi-book ordering; debounce/threshold behavior; restart replan from coverage.
- Binary-search helpers: audio↔text anchor lookup, sentence boundary/display-offset lookup, token range bounds, edge cases (empty map, single anchor, before/after endpoints).
- Sentence snapping: anchor timestamps land on sentence boundaries; `SyncMap` interpolation at sentence granularity.
- Invalidation: text change keeps transcripts and invalidates anchors; audio change invalidates chunks; algorithm change reuses transcripts; model/language change selects correct cache.
- Resource policy: shared pool count cap, P3 only in spare slots/after active complete, off/focus clearing, shutdown cancellation.
- Coarse-to-fine: sparse seed plan then densify; jump without nearby anchors uses approximate estimate and converges.

### Integration tests (fake transcriber + generated audio)

- Normal read from start: focus chunk aligned first, prefetch ahead before remainder; progress/events emitted.
- Jump to middle + immediate sync: P0 destination job returns anchor before P2/P3 work; UI never waits.
- Recognize after N minutes of reading: work centered at current text position.
- Multi-book idle: after active book P2 drains, P3 processes other unfinished books; new focus preempts P3 promptly.
- Cancellation/restart: cancel mid-book, reopen orchestrator, verify resumed work skips cached chunks and completes.
- Concurrency: TSan stress for attach/detach/focus/seek/events; monotonic anchors under parallel execution.

### Benchmarks / acceptance targets

- Time to first sentence-level anchor after jump/Recognize (P0 latency).
- Preemption delay from starting P3 to running P0 job.
- Full-book throughput and device utilization with background saturation vs. foreground responsiveness/headroom.
- Anchor lookup/lookup-window construction time (must be logarithmic, not proportional to book size).
- Restart resume time and zero duplicate Whisper work for cached chunks.
- Memory/context count bound with multiple books processed.

## 11. Implementation slices

1. **Types + pure planner** — done: `SyncOrchestrator` public types/header, `SyncPlanner` producing desired work from focus/coverage/anchor summary, unit tests (no audio/threads).
2. **Orchestrator core + executor** — done: book registry, focus debounce, dispatcher over `JobScheduler`, shared `TranscriberPool`, per-book serial commit, progress/events, attach/detach/shutdown, restart replan.
3. **Alignment/query optimizations** — done: sentence boundary index + binary-search helpers, sentence-snapped anchors, known-window/estimate prediction, cached snapshot invalidation, text/audio fingerprints in coverage.
4. **Background & multi-book policy** — implemented: prefetch direction/rate, full-capacity saturation with headroom, automatic P3 other-book continuation + fairness, background-processing toggle, platform idle/mobile power gating (`gateBackgroundOnPower` + `setPlatformPowerState`: on battery P2/P3 run only while idle, low-power mode disables them, P0/P1 stay ungated; wired through `reader_engine_set_platform_power_state` / `reader_engine_power_state_json`). Host platform adapters (Android battery/idle callbacks, Flutter plugin) still need to report state.
5. **CAPI/Flutter wiring** — done: engine-owned orchestrator with shared transcriber pool, orchestrator-backed intents/progress/events (`sync_progress`, `book_completed`, `book_degraded`), compatibility wrappers for existing sync calls, automatic focus reporting from saved positions/playback, Flutter progress indicator and "Synchronize here" action.
6. **Verification** — remaining: integration/TSan tests, benchmarks for P0 latency/preemption/throughput/restart (unit/component tests and docs are in place).

## 12. Open decisions

- Exact default batch sizes and prefetch window (tune with measurements; reading ~1 page/min, playback typically 1x).
- Mobile/background policy defaults (charging/idle only vs. user toggle): the engine now supports `gateBackgroundOnPower` (off by default for desktop); mobile hosts should enable it and report battery/idle/low-power state from platform callbacks.
- Whether sparse seed-pass anchors should be enabled by default for newly imported books or only after user navigation requests; decide from benchmark cost on long books.
- Whether `requestSyncAt` needs a return token for UI cancellation; likely unnecessary because focus/latest request supersedes by book.
- Whether to expose a per-book background-processing toggle in the library UI (already supported in config/state shape).
