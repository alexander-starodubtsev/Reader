#pragma once

/**
 * @file
 * @brief Structured transcript result types with word timestamps.
 * @addtogroup group_core_sync
 * @{
 */

#include <string>
#include <vector>

/// Word-level timestamp emitted by structured transcription.
struct TranscriptWord {
    double startSeconds = 0.0;
    double endSeconds = 0.0;
    std::string text;
    double confidence = 0.0;
};

/// Timestamped transcription segment.
struct TranscriptSegment {
    double startSeconds = 0.0;
    double endSeconds = 0.0;
    std::string text;
    std::vector<TranscriptWord> words;
};

/**
 * @brief Structured transcription result with absolute book timestamps.
 *
 * Times are absolute book seconds when produced with a non-zero
 * chunkStartSeconds offset. `noSpeech` marks silence/music chunks so they
 * can be cached and skipped without repeated transcription.
 */
struct TranscriptResult {
    std::vector<TranscriptSegment> segments;
    std::string language;
    std::string model;
    double chunkStartSeconds = 0.0;
    double chunkEndSeconds = 0.0;
    bool noSpeech = false;

    /// Concatenates all segment texts.
    std::string fullText() const;
};

/** @} */ // group_core_sync
