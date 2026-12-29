#pragma once

/**
 * @file
 * @brief Per-book session facade: text, search, sync, positions and events.
 * @addtogroup group_app_services
 * @{
 */

#include "reader/Audio/AudioFilesBase.hpp"
#include "reader/Storage/BookStore.hpp"
#include "reader/Sync/SyncService.hpp"
#include "reader/Text/TextImporter.hpp"
#include "reader/Text/TextStore.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

/// Events published by an open BookSession.
enum class BookEventType : std::uint8_t {
    /// Text was imported or replaced.
    TextImported,
    /// Anchors/sync map or alignment coverage changed.
    SyncMapChanged,
    /// Reading or listening position was updated.
    PositionChanged,
};

struct BookEvent {
    BookEventType type = BookEventType::PositionChanged;
};

/**
 * @brief An opened book: canonical text, search, sync map and saved positions.
 *
 * BookSession owns the per-book BookStore and (optionally) the AudioFilesBase
 * metadata facade for one book directory. It performs no background work on
 * its own; callers run import/transcription/alignment through the scheduler or
 * dedicated services. All methods are thread-safe, and operations that touch
 * text/search/sync are safe to call while background workers write anchors.
 *
 * Listeners are invoked synchronously on the thread that produced the event
 * (possibly a worker thread); a UI adapter must marshal them to its UI thread.
 */
class BookSession {
  public:
    /// Key in `book_meta` used for the last text position, "listen" for audio.
    static constexpr const char* kKeyTextPosition = "reader.text_position";
    static constexpr const char* kKeyListen = "listen";
    /// Book language override/detection stored in `book_meta`.
    static constexpr const char* kKeyLanguage = "reader.language";
    static constexpr const char* kKeyLanguageSource = "reader.language_source";

    using Listener = std::function<void(const BookEvent&)>;

    /// @param bookDir Book directory (contains audio files/text and `.book_cache`).
    explicit BookSession(const std::string& bookDir);
    ~BookSession();

    BookSession(const BookSession&) = delete;
    BookSession& operator=(const BookSession&) = delete;

    /**
     * @brief Opens/migrates the cache and optionally prepares audio metadata.
     *
     * @param prepareAudio If true, scans the directory with AudioFilesBase and
     *        makes audio duration/transcription playback metadata available.
     *        This may perform file probes; call it off the UI thread.
     */
    void prepare(bool prepareAudio = true);

    const std::string& bookDir() const;

    BookStore& store();
    const BookStore& store() const;

    /// Null until prepare(prepareAudio = true) has been called.
    AudioFilesBase* audio();
    const AudioFilesBase* audio() const;

    // ---- Text -----------------------------------------------------------

    /// Imports a text file (path relative to bookDir or absolute) off-thread.
    TextImportResult importTextFile(const std::string& path, const std::string& format = "");

    /// Imports already-loaded text (useful for tests and clipboard paste).
    TextImportResult importText(const std::string& text, const std::string& format = "txt",
                                const std::string& sourceName = "<memory>");

    bool hasText() const;
    std::optional<TextDocument> document() const;
    std::string displayText() const;
    std::vector<TextNode> nodes() const;
    std::optional<TextNode> node(int64_t nodeId) const;
    std::vector<TextToken> tokensInRange(int64_t globalStart, int64_t globalEnd) const;
    std::vector<TextToken> tokensForNode(int64_t nodeId) const;
    std::optional<TextToken> tokenAtDisplayOffset(size_t byteOffset) const;
    SearchResult search(const std::string& query, const SearchOptions& options = {}) const;

    // ---- Sync -----------------------------------------------------------

    SyncService& sync();
    const SyncService& sync() const;

    SyncMap syncMap(bool includeTentative = true) const;
    std::optional<TextPosition> audioToText(double audioSeconds,
                                            bool includeTentative = true) const;
    std::optional<double> textToAudio(const TextPosition& position,
                                      bool includeTentative = true) const;
    double audioDuration() const;

    // ---- Positions ------------------------------------------------------

    void saveTextPosition(const TextPosition& position);
    std::optional<TextPosition> loadTextPosition() const;

    void saveAudioPosition(double seconds);
    double loadAudioPosition() const;

    // ---- Language -------------------------------------------------------

    /// Returns the persisted book language code (empty = not chosen/detected).
    std::string loadLanguage() const;
    /// Returns how the language was set: "detected", "manual", or empty.
    std::string loadLanguageSource() const;
    /**
     * @brief Persists the book language and its origin ("detected"/"manual").
     *
     * Empty @p language clears the stored language and source.
     */
    void saveLanguage(const std::string& language, const std::string& source = "manual");

    // ---- Events ---------------------------------------------------------

    /// Registers a listener; returns an id for unsubscribe().
    int subscribe(Listener listener);
    void unsubscribe(int listenerId);

    /// Emits an event to all current listeners (exceptions from listeners are swallowed).
    void notify(const BookEvent& event);

  private:
    std::string bookDir_;
    std::unique_ptr<BookStore> store_;
    std::unique_ptr<AudioFilesBase> audio_;
    std::unique_ptr<TextStore> text_;
    std::unique_ptr<SyncService> sync_;

    mutable std::mutex listenerMutex_;
    std::map<int, Listener> listeners_;
    int nextListenerId_ = 1;
};

/** @} */ // group_app_services
