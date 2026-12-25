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
- Current-minute anchors are produced ahead of the playback position on normal hardware; navigation far from the preprocessed area triggers high-priority work for the destination first.
- When the current book's nearby work is complete, background capacity is used for other opened books without slowing the current book or UI.
- Search over a 100k–500k word book returns first results in interactive time and does not degrade linearly with book size in the UI thread.
- All synchronization, indexing, and transcription state survives restart and resumes from checkpoints.

## 2. Current state and starting point

Existing code:

- `include/reader/Audio/`: public API (`AudioFilesBase`, `Decoder`, `AudioTranscriber`, `AudioTarget`, `FileInfo`).
- `src/Audio/` → static library `reader_audio` using FFmpeg, SQLite, whisper.cpp, spdlog.
- `AudioFilesBase`: scans an audiobook directory, probes files with FFmpeg, stores file metadata in `.book_cache/meta.db` (SQLite, WAL), stores positions in `book_meta`, and is thread-safe via an internal mutex. `locateByTime()` currently reads all file rows and sums durations per call.
- `Decoder`: sequential decode, seek, jump, absolute/relative position; not thread-safe, one instance per user/worker.
- `AudioTranscriber`: loads a Whisper model, transcribes raw float samples, caches detected language; returns only plain text, has no timestamps, and is not thread-safe.
- `src/main.cpp`: prototype CLI that hardcodes `books/my-book` and `external/whisper.cpp/models/ggml-tiny.bin`, transcribes a few 30-second chunks, and saves progress.
- Tests: GoogleTest, `AudioTests` for decoder/file base and a mock-whisper `TranscriberTests`.

Not yet implemented: text ingestion/model, search index, anchors/mapping, background scheduler, multi-book library, UI. There is no existing instruction/architecture document beyond `docs/audio-library.md` and `docs/logging.md`.

## 3. Target architecture

```
UI (framework TBD, kept thin)
  │  reads immutable view snapshots, sends user intents
  ▼
Application / BookSession layer
  ├─ LibraryService       opened books, recent positions, per-book state
  ├─ BookSession          text view, current position, sync map, events
  ├─ SearchService        indexed queries, snippets, occurrence list
  └─ SyncService          anchors, mapping, coverage, on-demand requests
          │
          ▼
Background runtime
  ├─ JobScheduler         priority, cancellation, per-book queues, capacity limits
  ├─ Audio pipeline       Decode range → Transcribe → Align → Anchor
  ├─ Text pipeline        Parse/import → Normalize/tokenize → Index
  └─ Storage writer       batched SQLite WAL writes, recovery/checkpoints
          │
          ▼
Per-book storage (`.book_cache/meta.db`, SQLite + FTS5)
  files, book_meta, text nodes/tokens, search index, transcripts, anchors,
  coverage/progress, schema migrations
```

Key boundary rules:

- The core (`reader_audio`, storage, scheduling, search, sync) must be UI-agnostic. UI only consumes snapshots/events and issues intents.
- UI thread never runs FFmpeg, Whisper, text parsing, full-text search over large result sets, or long SQLite transactions.
- `Decoder` remains single-threaded and owned per worker; `AudioTranscriber` remains non-thread-safe and is owned by one worker/context at a time. `AudioFilesBase` may remain the shared thread-safe metadata facade.
- A shared `BookStore` owns schema/migrations and serializes writes; hot reads use in-memory snapshots or short SQLite reads. Do not spread raw SQL across UI and audio code.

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
- Library-wide state (list of known books, paths, recent books/positions) needs a small application-level registry (either a global DB/config or explicit library folder scanning). Keep per-book data self-contained in `.book_cache/`.

## 8. Performance engineering plan

Performance is a requirement, so every major milestone includes measurement before optimization:

- Build repeatable benchmarks for: book scan/import, tokenization/FTS indexing, search latency (hot/cold, prefix/phrase), decode throughput, whisper transcription, anchor alignment, scheduler responsiveness/preemption, restart recovery.
- Use fixed synthetic + small real fixtures; measure p50/p95 and CPU/memory; compare against the baseline from the previous milestone; do not accept obvious regressions.
- Main optimization levers:
  - Never re-decode/re-transcribe cached chunks; key transcript cache by content hash + model/language/options.
  - Decode only requested audio ranges; avoid full-book decoding/prefetch; reuse sequential decoder state within a worker where safe.
  - Bound Whisper work (30–60 s chunks, model/language cached per worker, skip silence, limit concurrent contexts by memory), and keep model loading off the UI thread.
  - Use SQLite FTS5/inverted indexes, batched inserts, transactions, and prepared statements; eliminate linear scans and per-frame queries.
  - Keep hot immutable snapshots (anchor map, visible text range, prefix sums) in memory; update via batched events.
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

### Phase 3 — Background scheduler, multi-book, and sync service

- Implement priority queues, cooperative cancellation/checkpointing, worker/model pools, single writer/batched storage, per-book budgets, idle work on other books, and P0 destination handling.
- Wire `SyncService`/`BookSession` events: on-demand alignment near playhead/selection, seek preemption, approximate map fallback, completed-anchor notifications, library registry for multiple books.
- Tests: priority/preemption ordering, cancel/restart correctness, concurrent workers + TSan, multi-book resource sharing, no UI-thread blocking (service-level latency assertions).
- Exit: navigation does not wait on background work; current book work wins over other-book work; idle capacity is used across books; no lost/corrupt state under restarts.

### Phase 4 — Application interface

- Choose/confirm UI framework (Qt6 is commented in CMake; keep core layer UI-agnostic).
- Implement reader view with text rendering, synchronized highlight/scroll, click-word-to-audio, play/pause/seek/jump, search panel with incremental results/snippets, book library/recent positions, and subtle background processing status.
- Connect UI only through snapshots/events; avoid blocking calls and full-view rebuilds on each anchor; virtualize large books.
- Exit: interactive flows above work without visible delays; large-book scrolling and search remain responsive; UX validates that sync refinement is unnoticeable.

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

- **UI framework/platform:** Qt6 is only commented out in the build; confirm target OS/UI stack before Phase 4. Core must not depend on this decision.
- **Supported text formats/DRM:** confirm initial formats (TXT/EPUB/FB2) and whether any DRM/encrypted input is out of scope.
- **FTS5 availability:** verify SQLite build from Conan includes FTS5; if not, enable it or implement/choose fallback index early in Phase 0/1.
- **Alignment quality vs. text/audio mismatch:** real audiobooks may have intros, abridged text, or different editions; confidence/fallback/manual correction behavior must be defined.
- **Whisper cost/memory:** model choice, quantization, CPU/GPU support, and concurrency cap need measurement; must not assume unlimited parallel transcription.
- **Anchor cadence definition:** fixed 60 s audio intervals with sentence/token snapping; confirm whether dense anchors for difficult passages and exact storage/UI semantics are acceptable.
- **Multi-book policy:** how many books to preprocess while idle, and whether to expose a user setting for background processing/CPU/disk limits.
- **Language support:** initial normalization/alignment assumptions for Cyrillic/Latin; add language-specific tokenizers/phonetic rules only if measurements show a need.
