# C API Implementation (`reader_capi`)

Public header: `include/reader/capi/reader_capi.h`  
Sources: `src/Capi/reader_capi.cpp`, `src/Capi/JsonWriter.hpp`  
Public guide: [docs/capi.md](../../docs/capi.md)

`reader_capi` is a shared library exposing an opaque-handle C ABI over
`reader_app`/`reader_core` so the Flutter UI (and any other frontend) can use
the engine via `dart:ffi` without C++ ABI coupling.

## Layout

- `reader_capi.cpp`:
  - `ReaderEngine`: library registry, `JobScheduler`, one engine-owned
    `SyncOrchestrator` with a shared transcriber pool, open books map, event
    queue (bounded at 1024 events, oldest dropped).
  - `ReaderBook`: `BookSession`, `NullAudioOutput`, `PlaybackController`, event
    listener, saved library record; sync work is delegated to the engine's
    orchestrator and detached on close.
  - JSON serializers using `JsonWriter.hpp` helpers (`quote`, `number`,
    `boolean`, names for node/anchor/coverage statuses).
  - Every exported function wraps its body in `guard()` which clears
    thread-local error state, catches exceptions and converts them to
    `NULL`/`0`/`NaN` plus a message in `reader_last_error()`.
- `JsonWriter.hpp`: JSON string escaping (including control characters),
  finite number formatting with `null` for non-finite, booleans, and enum names.

## ABI conventions

- `READER_CAPI_ABI_VERSION` is `1`; `reader_capi_abi_version()` reports it.
- Handles are `ReaderEngine*` and `ReaderBook*`; both accept NULL safely on
  close/destroy.
- Functions returning `char*` allocate with `malloc`; callers release with
  `reader_free()`. JSON responses are UTF-8.
- Errors are thread-local (`reader_last_error()`) and valid until the next CAPI
  call on the same thread. "Not found" for object queries is JSON `null`, while
  internal/argument errors return `NULL`.
- Engine creation initializes logging if no `"app"` logger exists (falling back
  to a bare spdlog logger if file logging cannot be set up).
- Heavy operations (book open, text import, search, sync requests) perform I/O
  or schedule jobs; frontends should call them off the UI thread.

## Lifecycle

1. `reader_engine_create(&config)` — requires `library_db_path`; configures
   pipeline model/language/chunk/max-transcriber settings. `worker_count <= 0`
   lets the scheduler choose `hardware - 1` (min 1); values are clamped
   (workers ≤ 64, transcribers ≤ 16).
2. Library functions add/list/update/remove book directories in `library.db`.
3. `reader_book_open(engine, id)` or `reader_book_open_dir(...)` creates a
   `BookSession`, prepares the store, attempts text import from the registered
   text source (warning-only), prepares audio metadata (warning-only), subscribes
   session events, attaches the session to the orchestrator, and creates
   playback over `NullAudioOutput` when audio is available.
4. Book functions read/import/search/sync/playback/save positions; explicit
   sync intents and persisted-position/playback focus updates go through the
   orchestrator.
5. `reader_book_close(book)` detaches the book from the orchestrator and
   destroys playback, session and subscriptions.
6. `reader_engine_destroy(engine)` shuts down the orchestrator, closes remaining
   books, then destroys the scheduler/library.

Events: session events (`text_imported`, `sync_map_changed`,
`position_changed`), playback state transitions (`playback_state`), and
orchestrator events (`sync_progress`, `book_completed`, `book_degraded`, with a
nested `progress` object) are pushed into the engine queue with monotonically
increasing `seq` and `bookId`; `reader_engine_poll_events_json()` drains and
clears the queue.

## Adding a C API function

1. Add the declaration with `READER_CAPI_EXPORT` and Doxygen docs to
   `include/reader/capi/reader_capi.h`.
2. Implement it inside `extern "C"` in `reader_capi.cpp` wrapped in
   `return guard("function_name", [&]() -> Result { ... });`.
3. Validate handles/arguments; throw `std::runtime_error` for errors so
   `guard` sets the thread-local message.
4. Serialize JSON with `capi_json::quote`/`number` and `copyString`.
5. Add tests in `tests/Capi/ReaderCapiTests.cpp` and, for UI-facing calls,
   bindings in `reader_ui/lib/native/capi_bindings.dart`.
6. Bump `READER_CAPI_ABI_VERSION` only for incompatible changes and update
   `docs/capi.md`.

## Notes and current limits

- Explicit sync requests fail cleanly when `model_path` is empty; focus and
  progress/events still work, but background processing is disabled and focus
  setters are no-ops.
- Playback uses `NullAudioOutput` (silent clock); real platform audio adapters
  are not yet wired.
- Sync CAPI calls are orchestrator-backed: `request_sync_at` /
  `request_sync_around_audio` are the primary intents, and
  `request_sync_range`/`request_sync_around` remain compatibility wrappers.
- Node filter constants: `READER_NODES_ALL (-1)`, `READER_NODES_BLOCKS (-2)`.
- Search `limit` is clamped to ≤ 500 in the implementation; see
  `docs/capi.md` for JSON shapes.
