#pragma once

/**
 * @file
 * @brief Local anchor-guided alignment engine and configuration.
 * @addtogroup group_core_sync
 * @{
 */

#include "reader/Sync/Anchor.hpp"
#include "reader/Sync/Transcript.hpp"
#include "reader/Text/TextModel.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

/// A normalized text token reference used by the alignment engine.
struct TextTokenRef {
    int64_t globalIndex = -1;
    int64_t nodeId = -1;
    int tokenIndex = -1;
    std::string text;
    /// Byte offsets into canonical display text.
    size_t displayStart = 0;
    size_t displayEnd = 0;
};

/// A normalized transcript token with absolute audio timestamps.
struct TranscriptToken {
    std::string text;
    double startSeconds = 0.0;
    double endSeconds = 0.0;
    double confidence = 0.0;
};

/// Configuration for local anchor-guided alignment.
struct AlignmentConfig {
    /// Nominal target anchor cadence in seconds.
    double nominalAnchorSeconds = 60.0;
    /// Fallback speaking rate when no local rate estimate exists.
    double defaultTokensPerSecond = 2.5;
    /// Base half-window size in text tokens around the prediction.
    int baseWindowTokens = 200;
    /// Banded DP radius in tokens around a candidate diagonal.
    int bandWidth = 32;
    /// Maximum candidate diagonals to align exactly.
    int maxCandidates = 5;
    /// Confidence threshold for confirmed anchors.
    double confirmedThreshold = 0.75;
    /// Confidence threshold for tentative anchors / acceptance.
    double tentativeThreshold = 0.45;
    /// Maximum local window expansions before optional global fallback.
    int maxWindowExpansions = 3;
    /// Allow the rare whole-book fallback when local alignment fails.
    bool allowGlobalFallback = true;
    /// Algorithm version stored with produced anchors.
    int algorithmVersion = 1;
    /// Model version stored with produced anchors.
    std::string modelVersion;
    /// Maximum output tokens per transcript token split (internal safety).
    int maxTranscriptTokens = 20000;
};

/// Result of aligning a transcript chunk to a text window.
struct AlignmentResult {
    bool hasAlignment = false;
    bool accepted = false;
    Anchor candidate;
    double confidence = 0.0;
    double score = 0.0;
    double candidateMargin = 0.0;
    int matchedTokens = 0;
    int transcriptTokens = 0;
    int64_t windowStartGlobal = -1;
    int64_t windowEndGlobal = -1;
    int64_t expectedGlobalToken = -1;
    int expansions = 0;
    bool usedGlobalFallback = false;
    std::string reason;
};

/// Flattens structured transcript segments/words into normalized timed tokens.
std::vector<TranscriptToken> flattenTranscriptTokens(const TranscriptResult& transcript);

/**
 * @brief Local, anchor-guided audio-to-text alignment engine.
 *
 * Aligns a small transcript against a bounded text window predicted from
 * the previous anchor. Candidate diagonals are seeded from matching tokens
 * and refined with a banded semi-global DP tolerant of ASR substitutions,
 * insertions and deletions.
 */
class Aligner {
  public:
    /**
     * @brief Aligns transcript tokens against the provided text window.
     *
     * @param textTokens Candidate text token window in display order.
     * @param transcriptTokens Normalized transcript tokens with timestamps.
     * @param previousAnchor Optional previous anchor used for consistency.
     * @param chunkStartSeconds Absolute start time of the audio chunk.
     * @param targetAudioSeconds Time inside the chunk where the anchor is desired
     *        (typically chunkStart + nominal minute, clamped to chunk end).
     * @param expectedGlobalToken Predicted text token for target time (-1 unknown).
     * @param config Alignment settings.
     */
    static AlignmentResult align(const std::vector<TextTokenRef>& textTokens,
                                 const std::vector<TranscriptToken>& transcriptTokens,
                                 const Anchor* previousAnchor, double chunkStartSeconds,
                                 double targetAudioSeconds, int64_t expectedGlobalToken,
                                 const AlignmentConfig& config = {});
};

/** @} */ // group_core_sync
