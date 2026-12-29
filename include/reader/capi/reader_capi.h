#ifndef READER_CAPI_H
#define READER_CAPI_H

/**
 * @addtogroup group_capi
 * @{
 */

#include <stdint.h>

/**
 * @file reader_capi.h
 * @brief Stable C ABI exposing the Reader application services to UI layers.
 *
 * The header is consumed by Flutter via `dart:ffi` and can also be used by
 * tests or other frontends. All JSON returned by functions returning `char*`
 * is UTF-8 and must be released with reader_free(). Functions that return
 * NULL have set a human-readable message retrievable via reader_last_error()
 * (thread-local, valid until the next CAPI call on the same thread).
 *
 * Thread-safety: engine, library, book, sync and playback functions may be
 * called from multiple threads. Calls marked as heavy (open, import, search,
 * sync jobs) may perform file I/O or SQLite work and should be issued from a
 * worker isolate/thread by the UI.
 */

#ifdef __cplusplus
extern "C" {
#endif

#if defined(_WIN32)
#if defined(READER_CAPI_BUILD)
#define READER_CAPI_EXPORT __declspec(dllexport)
#else
#define READER_CAPI_EXPORT __declspec(dllimport)
#endif
#else
#define READER_CAPI_EXPORT __attribute__((visibility("default")))
#endif

/// Opaque engine handle: scheduler, library registry and shared events.
typedef struct ReaderEngine ReaderEngine;
/// Opaque opened-book handle: session, sync pipeline and playback.
typedef struct ReaderBook ReaderBook;

/// ABI version of this header, exposed for runtime compatibility checks.
#define READER_CAPI_ABI_VERSION 1U

/// Node kind filters for reader_book_nodes_json().
enum ReaderNodeKindFilter : int8_t {
    /// All nodes (document/chapter/heading/paragraph/sentence).
    READER_NODES_ALL = -1,
    /// Only heading (2) and paragraph (3) blocks, in display order.
    READER_NODES_BLOCKS = -2,
};

/**
 * @brief Configuration passed to reader_engine_create().
 *
 * Zero-init or designated initializers are recommended. NULL string fields are
 * treated as empty. `worker_count <= 0` selects the default (CPU count - 1, min
 * 1); `max_transcribers <= 0` selects 1; `chunk_seconds <= 0` selects 30.
 */
typedef struct ReaderEngineConfig {
    /// Path to the global library registry database (required).
    const char* library_db_path;
    /// Whisper model file. Empty disables sync job processing.
    const char* model_path;
    /// Recognition language (empty = auto-detect).
    const char* language;
    int32_t worker_count;
    int32_t max_transcribers;
    double chunk_seconds;
    /// Gate P2/P3 background sync on platform power state (mobile battery
    /// policy). 0 keeps background work independent of power state.
    int32_t gate_background_on_power;
} ReaderEngineConfig;

/// Returns READER_CAPI_ABI_VERSION of the loaded library.
READER_CAPI_EXPORT unsigned int reader_capi_abi_version(void);

/// Returns the last error message for this thread (empty string if none).
READER_CAPI_EXPORT const char* reader_last_error(void);

/// Releases a string returned by any CAPI function.
READER_CAPI_EXPORT void reader_free(char* text);

/**
 * @brief Creates an engine (initializes logging if needed, opens the library).
 * @return Engine handle or NULL on error.
 */
READER_CAPI_EXPORT ReaderEngine* reader_engine_create(const ReaderEngineConfig* config);

/**
 * @brief Shuts down the scheduler and releases the engine.
 *
 * Any books still open are closed first. All ReaderBook handles obtained from
 * this engine become invalid and must not be used afterwards.
 */
READER_CAPI_EXPORT void reader_engine_destroy(ReaderEngine* engine);

/// JSON: {"pending":n,"running":n,"workers":n,"activeBook":"..."}.
READER_CAPI_EXPORT char* reader_engine_job_stats_json(ReaderEngine* engine);

/**
 * @brief Enables/disables background (P2/P3) sync processing for attached books.
 * @return 1 on success, 0 on failure.
 */
READER_CAPI_EXPORT int reader_engine_set_background_processing(ReaderEngine* engine,
                                                               int32_t enabled);

/**
 * @brief Reports platform power/idle state for background sync gating.
 *
 * Only takes effect when gate_background_on_power was set on the engine config.
 * On battery, P2/P3 background sync runs only while `idle` is non-zero; low-power
 * mode disables it. P0/P1 focus work is never gated.
 * `power_source`: 0 = unknown, 1 = battery, 2 = charging.
 * @return 1 on success, 0 on failure.
 */
READER_CAPI_EXPORT int reader_engine_set_platform_power_state(ReaderEngine* engine,
                                                              int32_t power_source, int32_t idle,
                                                              int32_t low_power_mode);

/**
 * @brief JSON: {"powerSource":"unknown|battery|charging","idle":bool,
 * "lowPowerMode":bool,"gateBackgroundOnPower":bool,
 * "backgroundProcessing":bool,"backgroundActive":bool}.
 */
READER_CAPI_EXPORT char* reader_engine_power_state_json(ReaderEngine* engine);

/**
 * @brief Drains queued events.
 *
 * JSON array of events:
 * {"seq":n,"type":"text_imported|sync_map_changed|position_changed|playback_state|
 *  sync_progress|book_completed|book_degraded",
 *  "bookId":n,"playbackState":"..." (only for playback_state),
 *  "progress":{...} (only for sync_progress/book_completed/book_degraded)}.
 */
READER_CAPI_EXPORT char* reader_engine_poll_events_json(ReaderEngine* engine);

// ---------------------------------------------------------------------------
// Library registry
// ---------------------------------------------------------------------------

/// JSON array of books ordered by most recently opened/added first.
READER_CAPI_EXPORT char* reader_library_list_json(ReaderEngine* engine);

/// Adds/updates a book directory; JSON object of the registered book.
READER_CAPI_EXPORT char* reader_library_add_json(ReaderEngine* engine, const char* book_dir,
                                                 const char* title, const char* author);

/// Updates title/author metadata. Returns 1 on success, 0 on failure.
READER_CAPI_EXPORT int reader_library_update(ReaderEngine* engine, int64_t book_id,
                                             const char* title, const char* author);

/// Associates an imported text source with a book. Returns 1 on success.
READER_CAPI_EXPORT int reader_library_set_text_source(ReaderEngine* engine, int64_t book_id,
                                                      const char* text_path, const char* format);

/// Removes a book from the registry (files are untouched). Returns 1 on success.
READER_CAPI_EXPORT int reader_library_remove(ReaderEngine* engine, int64_t book_id);

// ---------------------------------------------------------------------------
// Open book
// ---------------------------------------------------------------------------

/**
 * @brief Opens a registered book (prepares cache, audio metadata and text).
 *
 * Heavy: may scan/probe audio files and import the registered text source.
 * Returns NULL on error.
 */
READER_CAPI_EXPORT ReaderBook* reader_book_open(ReaderEngine* engine, int64_t book_id);

/**
 * @brief Registers a book directory if needed and opens it.
 */
READER_CAPI_EXPORT ReaderBook* reader_book_open_dir(ReaderEngine* engine, const char* book_dir,
                                                    const char* title, const char* author);

/// Closes a book and releases its handles. Safe with NULL.
READER_CAPI_EXPORT void reader_book_close(ReaderBook* book);

/// Returns the library book id.
READER_CAPI_EXPORT int64_t reader_book_id(const ReaderBook* book);

/**
 * @brief JSON snapshot of book metadata and saved positions.
 *
 * {"bookId":n,"bookDir":"...","title":"...","author":"...","hasText":b,
 *  "hasAudio":b,"duration":d,"audioPosition":d,"textPosition":{...}|null,
 *  "document":{...}|null,"anchorCount":n}
 */
READER_CAPI_EXPORT char* reader_book_info_json(ReaderBook* book);

/**
 * @brief Detects the spoken language from several positions in the book.
 *
 * Heavy: loads the Whisper model and decodes excerpts from different parts of
 * the audiobook. Uses the staged 3 -> 5 -> 10 excerpt consensus rules. When a
 * language is reliably detected it is persisted on the book as "detected".
 *
 * JSON: {"language":"en","determined":true,"agreement":1.0,
 *        "samplesAnalyzed":3,"languageSource":"detected"}.
 * When undetermined, "language" is empty and "determined" is false.
 *
 * @return JSON string, or NULL on error (e.g. no model/audio configured).
 */
READER_CAPI_EXPORT char* reader_book_detect_language_json(ReaderBook* book);

/**
 * @brief Manually sets or resets the book's recognition language.
 *
 * Passing an empty string clears the override so auto-detection applies again.
 * Non-empty codes are validated and stored lowercase with source "manual".
 * Returns 1 on success, 0 on failure (unknown language code, invalid book).
 */
READER_CAPI_EXPORT int reader_book_set_language(ReaderBook* book, const char* language);

/// Imports a text file (relative to bookDir or absolute).
/// JSON: {"imported":b,"unchanged":b,"contentHash":"...","nodeCount":n,
///        "tokenCount":n,"displayLength":n}.
READER_CAPI_EXPORT char* reader_book_import_text_file_json(ReaderBook* book, const char* path,
                                                           const char* format);

/// Imports text from memory. JSON shape matches import_text_file_json.
READER_CAPI_EXPORT char* reader_book_import_text_json(ReaderBook* book, const char* text,
                                                      const char* format, const char* source_name);

/**
 * @brief Returns text nodes as a JSON array.
 *
 * @param book Opened book handle.
 * @param kind READER_NODES_ALL (-1), READER_NODES_BLOCKS (-2), or 0..4.
 * @param offset Zero-based index into the filtered node list.
 * @param limit Maximum nodes to return (<= 0 returns all remaining).
 */
READER_CAPI_EXPORT char* reader_book_nodes_json(ReaderBook* book, int32_t kind, int32_t offset,
                                                int32_t limit);

/// Returns a single node JSON object, or JSON "null" if not found.
READER_CAPI_EXPORT char* reader_book_node_json(ReaderBook* book, int64_t node_id);

/**
 * @brief Indexed FTS5 search with paging and snippets.
 *
 * JSON: {"query":"...","ftsQuery":"...","totalMatches":n,"hasMore":b,
 *        "hits":[{"nodeId":n,"parentId":n,"tokenIndex":n,"globalTokenIndex":n,
 *                 "displayStart":n,"displayEnd":n,"nodeDisplayStart":n,
 *                 "nodeDisplayEnd":n,"parentRelativeStart":n,
 *                 "parentRelativeEnd":n,"snippet":"...","displayText":"...",
 *                 "kind":n,"kindName":"...","score":d}]}
 */
READER_CAPI_EXPORT char* reader_book_search_json(ReaderBook* book, const char* query, int32_t limit,
                                                 int32_t offset, int32_t prefix_last,
                                                 int32_t sort_relevance, int32_t snippet_radius);

/// Token covering/nearest to a display byte offset, or JSON "null".
READER_CAPI_EXPORT char* reader_book_token_at_offset_json(ReaderBook* book, int64_t display_offset);

/**
 * @brief Maps a text position to audiobook time.
 * @return Seconds, or NAN if outside the synchronized range.
 */
READER_CAPI_EXPORT double reader_book_text_to_audio(ReaderBook* book, int64_t node_id,
                                                    int32_t token_index, int64_t global_token_index,
                                                    int64_t char_offset, int32_t include_tentative);

/**
 * @brief Maps a canonical display byte offset (e.g. a click position) to audio
 * time. Returns NAN when no token or sync mapping exists.
 */
READER_CAPI_EXPORT double reader_book_audio_time_for_text_offset(ReaderBook* book,
                                                                 int64_t display_offset,
                                                                 int32_t include_tentative);

// ---------------------------------------------------------------------------
// Synchronization orchestrator (focus-driven, multi-book)
// ---------------------------------------------------------------------------

/**
 * @brief Coarse synchronization progress for this book.
 *
 * JSON: {"state":"unavailable|idle|working|complete|degraded",
 *        "coveredSeconds":d,"totalSeconds":d,"fraction":d,
 *        "complete":b,"pendingJobs":n}.
 */
READER_CAPI_EXPORT char* reader_book_sync_progress_json(ReaderBook* book);

/**
 * @brief Reports the current text reading focus (cheap, non-blocking).
 *
 * Schedules P0/P1 work around the position when a model is configured.
 * Returns 1 on success.
 */
READER_CAPI_EXPORT int reader_book_set_focus_text(ReaderBook* book, int64_t node_id,
                                                  int32_t token_index, int64_t global_token_index,
                                                  int64_t char_offset);

/**
 * @brief Reports the current audio listening focus (cheap, non-blocking).
 *
 * `playing` and `playback_rate` describe current playback intent. Returns 1
 * on success.
 */
READER_CAPI_EXPORT int reader_book_set_focus_audio(ReaderBook* book, double audio_seconds,
                                                   int32_t playing, double playback_rate);

/**
 * @brief Explicit text destination request ("Synchronize"/"Recognize").
 *
 * Prioritizes alignment around the given text position immediately. Returns 1
 * on success; fails when no sync model is configured.
 */
READER_CAPI_EXPORT int reader_book_request_sync_at(ReaderBook* book, int64_t node_id,
                                                   int32_t token_index, int64_t global_token_index,
                                                   int64_t char_offset);

/**
 * @brief Explicit audio destination request (seek/jump). Returns 1 on success.
 *
 * Fails when no sync model is configured.
 */
READER_CAPI_EXPORT int reader_book_request_sync_around_audio(ReaderBook* book,
                                                             double audio_seconds);

/// Compatibility wrapper: prioritizes audio around the range's midpoint.
/// Returns 1 when accepted, 0 on failure. Prefer request_sync_around_audio.
READER_CAPI_EXPORT uint64_t reader_book_request_sync_range(ReaderBook* book, double start_seconds,
                                                           double end_seconds, int32_t priority);

/// Compatibility wrapper: prioritizes audio around a playhead.
/// Returns 1 when accepted, 0 on failure. `chunks_behind`, `chunks_ahead` and
/// `priority` are kept for ABI compatibility; the orchestrator plans windows.
READER_CAPI_EXPORT uint64_t reader_book_request_sync_around(ReaderBook* book, double center_seconds,
                                                            int32_t chunks_behind,
                                                            int32_t chunks_ahead, int32_t priority);

/// Cancels this book's pending/running sync work and pauses its planning until
/// the next focus/request/refresh. Returns number of cancelled chunks.
READER_CAPI_EXPORT uint64_t reader_book_cancel_sync(ReaderBook* book);

/**
 * @brief Resolves an audio time to a text position and sentence highlight.
 *
 * JSON: {"audioSeconds":d,"position":{...}|null,"sentence":{...}|null,
 *        "anchorCount":n,"duration":d,"hasAudio":b}
 *
 * `sentence` is the owning sentence node (or block node) with display offsets
 * relative to its parent paragraph (`relativeStart`/`relativeEnd` in UTF-8
 * bytes), suitable for highlighting inside a rendered paragraph.
 */
READER_CAPI_EXPORT char* reader_book_sync_snapshot_json(ReaderBook* book, double audio_seconds,
                                                        int32_t include_tentative);

/// JSON array of anchors: {audioSeconds,nodeId,tokenIndex,globalTokenIndex,
/// charOffset,confidence,status}.
READER_CAPI_EXPORT char* reader_book_sync_map_json(ReaderBook* book, int32_t include_tentative);

/// JSON array of coverage ranges: {startSeconds,endSeconds,status,error}.
READER_CAPI_EXPORT char* reader_book_coverage_json(ReaderBook* book);

// ---------------------------------------------------------------------------
// Playback
// ---------------------------------------------------------------------------

/// Playback controls. Each returns 1 on success, 0 if audio is unavailable.
/// They also report the new audio focus to the sync orchestrator.
READER_CAPI_EXPORT int reader_book_play(ReaderBook* book);
READER_CAPI_EXPORT int reader_book_pause(ReaderBook* book);
READER_CAPI_EXPORT int reader_book_toggle_play_pause(ReaderBook* book);
READER_CAPI_EXPORT int reader_book_stop(ReaderBook* book);
READER_CAPI_EXPORT int reader_book_seek(ReaderBook* book, double seconds);

/// JSON: {"state":"stopped|playing|paused|ended","position":d,"duration":d,
///        "hasAudio":b}.
READER_CAPI_EXPORT char* reader_book_playback_json(ReaderBook* book);

// ---------------------------------------------------------------------------
// Persisted positions
// ---------------------------------------------------------------------------

/// Saves the reading position and reports text focus. Returns 1 on success.
READER_CAPI_EXPORT int reader_book_save_text_position(ReaderBook* book, int64_t node_id,
                                                      int32_t token_index,
                                                      int64_t global_token_index,
                                                      int64_t char_offset);

/// Returns saved text position JSON or "null".
READER_CAPI_EXPORT char* reader_book_load_text_position_json(ReaderBook* book);

/// Saves the listening position (seconds) and reports audio focus. Returns 1.
READER_CAPI_EXPORT int reader_book_save_audio_position(ReaderBook* book, double seconds);

/// Returns the saved listening position in seconds (0 if none).
READER_CAPI_EXPORT double reader_book_load_audio_position(ReaderBook* book);

#ifdef __cplusplus
}
#endif

#ifdef __cplusplus
/// Linkage-friendly C++ alias for the C ABI header name.
#endif

/** @} */ // group_capi

#endif // READER_CAPI_H
