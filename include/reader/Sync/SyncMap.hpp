#pragma once

/**
 * @file
 * @brief Monotonic bidirectional audio/text interpolation map.
 * @addtogroup group_core_sync
 * @{
 */

#include "reader/Sync/Anchor.hpp"

#include <optional>
#include <utility>
#include <vector>

/**
 * @brief Sorted anchor sequence with monotonic piecewise interpolation.
 *
 * Supports audioTime -> textPosition and textPosition -> audioTime.
 * Unprocessed regions are outside the anchor range; audioToText clamps
 * to the nearest endpoint while textToAudio returns nullopt outside the
 * mapped range.
 */
class SyncMap {
  public:
    SyncMap() = default;
    explicit SyncMap(std::vector<Anchor> anchors);

    /// Builds a map, sorting by audio and dropping rejected/non-monotonic anchors.
    static SyncMap fromAnchors(std::vector<Anchor> anchors);

    bool empty() const;
    size_t size() const;
    const std::vector<Anchor>& anchors() const;

    /// Audio timestamp -> interpolated text position (clamped to endpoints).
    std::optional<TextPosition> audioToText(double audioSeconds) const;

    /// Text position -> interpolated audio timestamp (nullopt outside range).
    std::optional<double> textToAudio(const TextPosition& position) const;

    /// Convenience overload using a global token index at a token boundary.
    std::optional<double> textToAudio(int64_t globalTokenIndex, size_t charOffset = 0) const;

    /// Bracket anchors containing an audio timestamp, if both exist.
    std::optional<std::pair<Anchor, Anchor>> audioInterval(double audioSeconds) const;

    /// True if anchors are strictly increasing in both audio and text.
    bool isMonotonic() const;

  private:
    std::vector<Anchor> anchors_;
};

/** @} */ // group_core_sync
