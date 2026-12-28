#pragma once

/**
 * @file
 * @brief SQLite persistence for anchors, transcripts and coverage.
 * @addtogroup group_core_sync
 * @{
 */

#include "reader/Storage/BookStore.hpp"
#include "reader/Sync/Anchor.hpp"
#include "reader/Sync/Transcript.hpp"
#include "reader/Text/TextModel.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

/// Returns current Unix time in seconds.
int64_t currentUnixSeconds();

/// Persists and validates anchors for one book.
class AnchorStore {
  public:
    explicit AnchorStore(BookStore& store);

    /**
     * @brief Validates monotonicity and inserts an active anchor.
     *
     * Rejects invalid values and candidates that break strict audio/text
     * monotonicity relative to existing non-rejected anchors. If an active
     * anchor with the same audio time exists, it is replaced only when the
     * new candidate has at least the same confidence.
     *
     * @return Persisted anchor with assigned id, or nullopt if rejected.
     */
    std::optional<Anchor> addAnchor(Anchor anchor);

    /// All anchors sorted by audio time. Rejected anchors are hidden by default.
    std::vector<Anchor> anchors(bool includeRejected = false) const;

    /// Anchors with a specific status sorted by audio time.
    std::vector<Anchor> anchorsWithStatus(AnchorStatus status) const;

    /// Anchor closest in audio time (preferring non-rejected), if any.
    std::optional<Anchor> nearestAnchor(double audioSeconds, bool includeRejected = false) const;

    /// Removes all anchors for the book (useful for full re-sync).
    void clear();

    /// Number of active (non-rejected) anchors.
    int64_t count() const;

  private:
    BookStore* store_;
};

/// Cache key fields for a transcribed audio chunk.
struct TranscriptCacheKey {
    std::string contentHash;
    std::string model;
    std::string language;
    std::string optionsHash;
    double chunkStartSeconds = 0.0;
    double chunkEndSeconds = 0.0;
};

/// Persists structured transcript results keyed by audio/model/language/options.
class TranscriptStore {
  public:
    explicit TranscriptStore(BookStore& store);

    /// Builds a stable cache key string.
    static std::string cacheKey(const TranscriptCacheKey& key);

    /// Stores or replaces a cached transcript result.
    void put(const TranscriptCacheKey& key, const TranscriptResult& result);

    /// Loads a cached transcript result.
    std::optional<TranscriptResult> get(const TranscriptCacheKey& key) const;

    /// True if a valid cached transcript exists for the key.
    bool contains(const TranscriptCacheKey& key) const;

    /// Removes a cached transcript.
    void remove(const TranscriptCacheKey& key);

    /// Removes cached transcripts for a different model or language if desired.
    void clear();

  private:
    BookStore* store_;
};

/// Processing state of an audio range.
enum class CoverageStatus : std::uint8_t {
    Processed,
    Failed,
    Unresolved,
};

std::string coverageStatusName(CoverageStatus status);
CoverageStatus coverageStatusFromName(const std::string& name);

/// Persisted coverage record for an audio range.
struct CoverageRange {
    int64_t id = 0;
    double startSeconds = 0.0;
    double endSeconds = 0.0;
    CoverageStatus status = CoverageStatus::Processed;
    int algorithmVersion = 1;
    std::string modelVersion;
    int retryCount = 0;
    std::string error;
    int64_t updatedAt = 0;
};

/// Tracks processed/failed audio ranges and checkpoint state.
class CoverageStore {
  public:
    explicit CoverageStore(BookStore& store);

    /// Adds or updates coverage for [startSeconds, endSeconds].
    void markRange(double startSeconds, double endSeconds, CoverageStatus status,
                   int algorithmVersion = 1, const std::string& modelVersion = "",
                   const std::string& error = "");

    /// All coverage records ordered by start time.
    std::vector<CoverageRange> ranges() const;

    /// True if a processed range with matching algorithm version covers [start, end].
    bool isCovered(double startSeconds, double endSeconds, int algorithmVersion = 1) const;

    /**
     * @brief Computes chunks of size chunkSeconds not yet processed.
     */
    std::vector<std::pair<double, double>>
    missingRanges(double durationSeconds, double chunkSeconds, int algorithmVersion = 1) const;

    /// Removes all coverage records (e.g. after a text/audio content change).
    void clear();

    /// Processing-state checkpoint helpers.
    std::string state(const std::string& key) const;
    void setState(const std::string& key, const std::string& value);

  private:
    BookStore* store_;
};

/** @} */ // group_core_sync
