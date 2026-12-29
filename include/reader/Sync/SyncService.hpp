#pragma once

/**
 * @file
 * @brief Alignment coordination, sync map queries and coverage state.
 * @addtogroup group_core_sync
 * @{
 */

#include "reader/Storage/BookStore.hpp"
#include "reader/Sync/Aligner.hpp"
#include "reader/Sync/SyncMap.hpp"
#include "reader/Sync/SyncStore.hpp"
#include "reader/Text/TextStore.hpp"

#include <optional>
#include <string>
#include <utility>
#include <vector>

/**
 * @brief Coordinates anchor generation, sync-map queries and coverage state.
 *
 * SyncService never blocks reading/search: callers can read the current
 * SyncMap (confirmed + tentative anchors) immediately while background
 * workers call alignTranscript() to add/refine anchors.
 */
class SyncService {
  public:
    explicit SyncService(BookStore& store);

    AnchorStore& anchors();
    const AnchorStore& anchors() const;
    TranscriptStore& transcripts();
    const TranscriptStore& transcripts() const;
    CoverageStore& coverage();
    const CoverageStore& coverage() const;

    /**
     * @brief Aligns a structured transcript result to the stored book text.
     *
     * Predicts the expected text position from the previous anchor and
     * local speaking rate, searches a bounded window, expands geometrically
     * on low confidence and finally validates monotonicity before persisting
     * tentative/confirmed anchors. Low-confidence results are recorded as
     * unresolved coverage instead of corrupting the map.
     */
    AlignmentResult alignTranscript(const TranscriptResult& transcript,
                                    const AlignmentConfig& config = {});

    /// Builds the current sync map from persisted anchors.
    SyncMap syncMap(bool includeTentative = true) const;

    /// Current estimated text position for an audio time.
    std::optional<TextPosition> audioToText(double audioSeconds,
                                            bool includeTentative = true) const;

    /// Current estimated audio time for a text position.
    std::optional<double> textToAudio(const TextPosition& position,
                                      bool includeTentative = true) const;

    /// Returns the previous anchor at or before an audio time (active anchors).
    std::optional<Anchor> previousAnchor(double audioSeconds, bool includeTentative = true) const;

    /// Total audio duration from the shared files table (0 if unavailable).
    double audioDuration() const;

  private:
    BookStore* store_;
    TextStore textStore_;
    AnchorStore anchorStore_;
    TranscriptStore transcriptStore_;
    CoverageStore coverageStore_;
};

/** @} */ // group_core_sync
