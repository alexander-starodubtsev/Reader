# Reader C API (`reader_capi`)

`reader_capi` is the stable C ABI that connects the UI (currently the Flutter
app in `reader_ui/`) to the C++ application services (`reader_app`). It is a
shared library (`libreader_capi.so` / `.dylib` / `.dll`) built from
`src/Capi/reader_capi.cpp`; the public contract lives in
`include/reader/capi/reader_capi.h`.

## Building and locating the library

The library is built with every preset:

```bash
just test                      # or: cmake --build --preset tests --parallel
# test build output:
build/tests/src/Capi/libreader_capi.so
# normal debug preset:
build/debug/src/Capi/libreader_capi.so
```

`reader_capi` is linked against the static `reader_app`/`reader_core`
libraries plus the Conan-provided shared libraries (FFmpeg, whisper.cpp,
spdlog). Builds set a build-tree `RUNPATH` for those dependencies, so the test
build can be loaded directly from the repository. For packaging, deploy
`libreader_capi` together with its runtime dependencies (or statically link the
platform-specific core), and point the UI at it with `READER_CAPI_LIB`.

## ABI rules

- `reader_capi_abi_version()` returns `READER_CAPI_ABI_VERSION` (currently
  `1`). Check it at startup before using the rest of the library.
- Opaque handles: `ReaderEngine*` and `ReaderBook*`.
- Functions returning `char*` return heap-allocated UTF-8 JSON. The caller owns
  the string and **must** release it with `reader_free()`. Functions that fail
  return `NULL`.
- Errors are thread-local: after a `NULL`/`0`/`NaN` result call
  `reader_last_error()` on the same thread. The message is valid until the next
  CAPI call on that thread.
- JSON-producing functions never return `NULL` for a valid handle except on
  internal failure; "not found" is represented as the JSON literal `null`
  (for example `reader_book_node_json`, `reader_book_load_text_position_json`).
- All functions are safe to call from different threads, with the usual
  lifetimes: destroy an engine only after all books opened from it have been
  closed, and never use a `ReaderBook*` after `reader_book_close()` or after
  its engine is destroyed. `reader_book_close(NULL)` and
  `reader_engine_destroy(NULL)` are no-ops.
- Heavy calls (opening a book, importing text, searching, sync requests) perform
  file I/O, SQLite work or schedule Whisper work. Issue them from a worker
  isolate/thread rather than a UI frame thread. Light polling calls
  (`playback_json`, `sync_snapshot_json`, `poll_events_json`) are safe to call
  periodically from the UI thread.
- `reader_engine_destroy()` closes any still-open books before shutting down the
  scheduler. Close books explicitly when the UI leaves the reader screen to
  release cache/file handles promptly.

## Configuration and lifecycle

```c
ReaderEngineConfig config = {
    .library_db_path = "/path/to/library.db",
    .model_path = "/path/to/ggml-tiny.bin", // empty disables sync jobs
    .language = "",                         // empty = auto-detect
    .worker_count = 0,                      // <= 0: default (CPU count - 1, min 1)
    .max_transcribers = 1,                  // <= 0: 1
    .chunk_seconds = 30.0,                  // <= 0: 30
    .gate_background_on_power = 0,          // 1: gate P2/P3 on power state (mobile)
};

ReaderEngine* engine = reader_engine_create(&config);
if (engine == NULL) {
    fprintf(stderr, "engine: %s\n", reader_last_error());
    return 1;
}
```

- `library_db_path` is required and holds the global library registry
  (`books` table: directory, title, author, text source, timestamps).
- `model_path` is required before explicit sync requests
  (`reader_book_request_sync_at`, `reader_book_request_sync_around_audio`, and
  the compatibility `reader_book_request_sync_range/around`) can succeed; with
  an empty path they return `0` and set the thread-local error to
  `sync model path is not configured`. Focus/progress/event calls still work
  with an empty path (the orchestrator is attached, but focus setters are
  no-ops and background processing stays disabled).
- Book cache and text/audio/sync data live in `<bookDir>/.book_cache/meta.db`.
- Logging is initialized automatically by `reader_engine_create` if the host
  has not initialized `Logging::Init()` already.

## Function groups

### Engine

| Function | Behavior |
| --- | --- |
| `reader_engine_job_stats_json` | JSON `{"pending":n,"running":n,"workers":n,"activeBook":"..."}` |
| `reader_engine_set_background_processing` | Enables/disables P2/P3 background sync for attached books; returns `1` (no-op when no model is configured). |
| `reader_engine_set_platform_power_state` | Reports platform power state (`power_source`: 0 unknown, 1 battery, 2 charging; `idle`; `low_power_mode`). When `gate_background_on_power` is set, P2/P3 run on battery only while idle and are disabled in low-power mode; P0/P1 are never gated. Returns `1` on success. |
| `reader_engine_power_state_json` | JSON `{"powerSource":"unknown\|battery\|charging","idle":bool,"lowPowerMode":bool,"gateBackgroundOnPower":bool,"backgroundProcessing":bool,"backgroundActive":bool}`. |
| `reader_engine_poll_events_json` | Drains the engine event queue; JSON array of events. Returns `[]` when empty. |

Event types:

```json
{"seq":1,"type":"text_imported","bookId":2}
{"seq":2,"type":"sync_map_changed","bookId":2}
{"seq":3,"type":"position_changed","bookId":2}
{"seq":4,"type":"playback_state","bookId":2,"playbackState":"playing"}
{"seq":5,"type":"sync_progress","bookId":2,"progress":{"state":"working","coveredSeconds":30,"totalSeconds":120,"fraction":0.25,"complete":false,"pendingJobs":1}}
{"seq":6,"type":"book_completed","bookId":2,"progress":{"state":"complete","coveredSeconds":120,"totalSeconds":120,"fraction":1,"complete":true,"pendingJobs":0}}
{"seq":7,"type":"book_degraded","bookId":2,"progress":{"state":"degraded","coveredSeconds":60,"totalSeconds":120,"fraction":0.5,"complete":false,"pendingJobs":0}}
```

`sync_progress`, `book_completed` and `book_degraded` carry a nested `progress`
object with the same shape as `reader_book_sync_progress_json`; the C API maps
orchestrator `anchor_map_updated` events too.

The queue is bounded (currently 1024 events; oldest events are dropped first).

### Library registry

| Function | Result |
| --- | --- |
| `reader_library_list_json` | JSON array of books, most recently opened/added first. |
| `reader_library_add_json` | Registers (or updates) a directory; returns the book JSON object. |
| `reader_library_update` | Updates title/author; returns `1` on success. |
| `reader_library_set_text_source` | Associates a text path/format; returns `1` on success. |
| `reader_library_remove` | Removes from registry only (files untouched); returns `1` on success. |

Book JSON:

```json
{
  "id": 1,
  "bookDir": "/books/my-book",
  "title": "My Book",
  "author": "Someone",
  "textPath": "/books/my-book/story.txt",
  "textFormat": "txt",
  "addedAt": 1760000000000,
  "lastOpenedAt": 1760000000000
}
```

### Opening and reading a book

- `reader_book_open(engine, book_id)` opens a registered book.
- `reader_book_open_dir(engine, book_dir, title, author)` registers the
  directory if needed and opens it. Null/empty title/author are allowed.
- `reader_book_close(book)` detaches the book from the engine's sync
  orchestrator, then closes playback, session and the book handle.
- `reader_book_id(book)` returns the library id.

`reader_book_info_json` returns:

```json
{
  "bookId": 1,
  "bookDir": "/books/my-book",
  "title": "My Book",
  "author": "Someone",
  "hasText": true,
  "hasAudio": true,
  "duration": 1234.5,
  "audioPosition": 12.0,
  "textPosition": {"nodeId": 5, "tokenIndex": -1, "globalTokenIndex": -1, "charOffset": 40},
  "document": {
    "sourcePath": "story.txt",
    "sourceFormat": "txt",
    "contentHash": "…",
    "nodeCount": 120,
    "tokenCount": 34000,
    "displayLength": 180000,
    "updatedAt": 1760000000000
  },
  "anchorCount": 4,
  "language": "en",
  "languageSource": "detected"
}
```

`textPosition` and `document` are `null` when absent. `language` is the book's
saved language (empty when unset); `languageSource` is one of `detected`,
`manual`, or empty. `hasAudio` is true when the book has at least one prepared
audio file; playback controls return `0` when it is false.

Language APIs:

- `reader_book_detect_language_json(book)` decodes excerpts from several
  positions in the audiobook and applies staged Whisper language detection:
  3 unanimous samples, otherwise 5 samples at >=80% agreement, otherwise 10
  samples at >=80% agreement. Returns
  `{"language":"en","determined":true,"agreement":1.0,"samplesAnalyzed":3,"languageSource":"detected"}`.
  When undetermined, `language` is empty and `determined` is false. A
  determined language is persisted on the book as `detected`.
- `reader_book_set_language(book, language)` stores a manual language override
  (Whisper language code, validated and lowercased) with source `manual`, or
  clears the override when `language` is empty so auto-detection applies again.
  Returns `1` on success, `0` on failure.

Sync uses the book's saved language when present; otherwise it detects the
language across multiple audiobook positions. Changing the language invalidates
the book's sync plan so it is recomputed with the new language.

Text APIs:

- `reader_book_import_text_file_json(book, path, format)` imports a text file
  relative to the book directory or absolute. JSON:
  `{"imported":b,"unchanged":b,"contentHash":"…","nodeCount":n,"tokenCount":n,"displayLength":n}`.
- `reader_book_import_text_json(book, text, format, source_name)` imports from
  memory with the same JSON result. Empty format is auto-detected (supported:
  `txt`, `fb2`, `epub`).
- `reader_book_nodes_json(book, kind, offset, limit)` returns an array of node
  objects. `kind` is `-1` (`READER_NODES_ALL`), `-2` (`READER_NODES_BLOCKS`,
  headings and paragraphs in display order) or a node-kind code `0..4`
  (document, chapter, heading, paragraph, sentence). `limit <= 0` returns all
  remaining nodes.
- `reader_book_node_json(book, node_id)` returns one node object or `null`.

Node object:

```json
{
  "id": 5, "parentId": 1, "orderIndex": 3, "kind": 3, "kindName": "paragraph",
  "depth": 1, "displayStart": 100, "displayEnd": 145,
  "text": "Alpha bravo charlie."
}
```

Search and token lookup:

- `reader_book_search_json(book, query, limit, offset, prefix_last,
  sort_relevance, snippet_radius)` performs indexed FTS5 search and returns:

```json
{
  "query": "echo",
  "ftsQuery": "echo",
  "totalMatches": 1,
  "hasMore": false,
  "hits": [{
    "nodeId": 11, "parentId": 5, "tokenIndex": 4, "globalTokenIndex": 12,
    "displayStart": 200, "displayEnd": 204,
    "nodeDisplayStart": 180, "nodeDisplayEnd": 220,
    "parentRelativeStart": 20, "parentRelativeEnd": 24,
    "snippet": "Delta echo foxtrot.", "displayText": "echo",
    "kind": 4, "kindName": "sentence", "score": 1.0
  }]
}
```

  `prefix_last=1` enables prefix search on the last token; `sort_relevance=1`
  uses BM25 relevance instead of text order. `limit` is clamped to `<= 500`;
  `snippet_radius <= 0` uses the service default.
- `reader_book_token_at_offset_json(book, display_offset)` returns
  `{"id":n,"nodeId":n,"tokenIndex":n,"globalIndex":n,"text":"…","displayStart":n,"displayEnd":n}`
  for the token at/nearest a UTF-8 display byte offset, or `null`. Negative
  offsets return `null`.

Text/audio mapping:

- `reader_book_text_to_audio(book, node_id, token_index, global_token_index,
  char_offset, include_tentative)` returns seconds, or `NaN` when no mapping
  exists.
- `reader_book_audio_time_for_text_offset(book, display_byte_offset,
  include_tentative)` maps a canonical display byte offset (e.g. a tap in the
  paragraph) to audio seconds, or `NaN` if no token/anchor exists.
- `include_tentative != 0` includes unconfirmed anchors.

### Synchronization (orchestrator-backed)

The engine owns one `SyncOrchestrator` and a shared `TranscriberPool` for all
open books. Focus-driven planning runs P0 (user-visible immediate), P1
(playhead prefetch), P2 (current-book remainder) and P3 (other unfinished
books) work according to the configured worker/transcriber limits. When
`model_path` is empty, explicit sync intents fail with
`sync model path is not configured` while progress/events remain available.

Focus and intents:

- `reader_book_set_focus_text(book, node_id, token_index, global_token_index,
  char_offset)` reports text reading focus; cheap and non-blocking, returns `1`.
- `reader_book_set_focus_audio(book, audio_seconds, playing, playback_rate)`
  reports audio listening focus; cheap and non-blocking, returns `1`.
- `reader_book_request_sync_at(book, node_id, token_index,
  global_token_index, char_offset)` is the explicit "Synchronize"/"Recognize"
  text destination request; returns `1`, or `0` when no sync model is configured.
- `reader_book_request_sync_around_audio(book, audio_seconds)` is the explicit
  seek/jump audio destination request; returns `1`, or `0` without a model.
- `reader_book_cancel_sync(book)` cancels this book's pending/running work,
  pauses its planning until the next focus/request/refresh, and returns the
  number of cancelled chunks.
- `reader_book_request_sync_range(book, start_seconds, end_seconds, priority)`
  and `reader_book_request_sync_around(book, center_seconds, chunks_behind,
  chunks_ahead, priority)` remain as compatibility wrappers over
  `request_sync_around_audio` (range uses its midpoint; `chunks_*`/`priority`
  are ignored); each returns `1` when accepted, `0` on failure.

Saving text/audio positions and playback controls (`play`, `pause`,
`toggle_play_pause`, `seek`, `stop`) automatically report focus to the
orchestrator when a model is configured.

Read-only progress and snapshots:

- `reader_book_sync_progress_json(book)` returns:

```json
{
  "state": "unavailable|idle|working|complete|degraded",
  "coveredSeconds": 30.0,
  "totalSeconds": 120.0,
  "fraction": 0.25,
  "complete": false,
  "pendingJobs": 1
}
```


- `reader_book_sync_snapshot_json(book, audio_seconds, include_tentative)`:

```json
{
  "audioSeconds": 12.0,
  "position": {"nodeId": 10, "tokenIndex": 1, "globalTokenIndex": 1, "charOffset": 0},
  "sentence": {
    "id": 100, "parentId": 10, "kind": 4,
    "displayStart": 0, "displayEnd": 20,
    "relativeStart": 0, "relativeEnd": 20,
    "text": "Alpha bravo charlie."
  },
  "anchorCount": 1,
  "duration": 1234.5,
  "hasAudio": true
}
```

  `position`/`sentence` are `null` when no anchor covers the time. For a
  sentence, `relativeStart`/`relativeEnd` are UTF-8 byte offsets relative to
  its parent paragraph, suitable for rendering a highlight inside the paragraph
  block. `sentence` may also be a block node when no sentence child exists.
- `reader_book_sync_map_json(book, include_tentative)` returns an array of
  `{audioSeconds,nodeId,tokenIndex,globalTokenIndex,charOffset,confidence,status}`.
- `reader_book_coverage_json(book)` returns an array of
  `{startSeconds,endSeconds,status,error}` ranges.

### Playback

All controls return `1` on success and `0` if audio is unavailable or the call
fails:

- `reader_book_play`, `reader_book_pause`, `reader_book_toggle_play_pause`,
  `reader_book_stop`, `reader_book_seek(book, seconds)`; these also report
  audio focus to the sync orchestrator.
- `reader_book_playback_json` returns:

```json
{"state": "stopped|playing|paused|ended", "position": 12.5, "duration": 1234.5, "hasAudio": true}
```

**Current limitation:** playback uses `NullAudioOutput`, an in-process output
that advances the position in real time without producing sound. The
`AudioOutput` abstraction in `reader_app` is the extension point for real
platform audio adapters (AAudio/CoreAudio/WASAPI/ALSA/PulseAudio, etc.).
Playback speed control is not implemented yet.

### Persisted positions

- `reader_book_save_text_position(book, node_id, token_index,
  global_token_index, char_offset)` returns `1` on success and reports text
  focus to the sync orchestrator.
- `reader_book_load_text_position_json(book)` returns
  `{"nodeId":n,"tokenIndex":n,"globalTokenIndex":n,"charOffset":n}` or `null`.
- `reader_book_save_audio_position(book, seconds)` returns `1` on success and
  reports audio focus to the sync orchestrator.
- `reader_book_load_audio_position(book)` returns seconds (`0` when none saved).

Positions are stored in the book's `.book_cache/meta.db` and are restored when
the book is reopened.

## Dart / Flutter binding

`reader_ui/lib/native/capi_bindings.dart` contains a typed `dart:ffi` wrapper
around every exported function, including UTF-8 marshalling and automatic
`reader_free()` of returned strings. `reader_ui/lib/native/native_backend.dart`
implements the UI-facing `ReaderBackend`/`OpenedBook` interfaces on top of it:

- Allocates `ReaderEngineConfig` strings and frees them after
  `reader_engine_create`.
- Runs heavy calls (`openBook`, `blocks`, `search`, `importTextFile`) in
  short-lived isolates; pointer addresses are shared safely because the engine
  and book handles live for the process/session lifetime. Destroys the engine
  only after its books are closed.
- Resolves the library in this order: `READER_CAPI_LIB` environment variable,
  executable-relative locations (`<exeDir>/lib`, `<exeDir>/Bundle`,
  `<exeDir>`), and build-tree paths relative to the current directory
  (`../build/tests/src/Capi`, `../build/debug/src/Capi`,
  `../build/release/src/Capi`, `build/tests/src/Capi`).
- Env overrides: `READER_LIBRARY_DB` (default user data path), `READER_MODEL_PATH`,
  `READER_MODEL_LANGUAGE`, `READER_CAPI_LIB`.

See [`flutter-ui.md`](flutter-ui.md) for running the app and tests.
