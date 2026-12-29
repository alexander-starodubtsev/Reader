#pragma once

/**
 * @file
 * @brief Audio-to-text anchor model and text position ordering.
 * @addtogroup group_core_sync
 * @{
 */

#include "reader/Text/TextModel.hpp"

#include <cstdint>
#include <string>

/// Lifecycle status of an audio-to-text anchor.
enum class AnchorStatus : std::uint8_t {
    Tentative,
    Confirmed,
    Rejected,
};

std::string anchorStatusName(AnchorStatus status);
AnchorStatus anchorStatusFromName(const std::string& name);

/**
 * @brief Maps an audio timestamp to a canonical text position.
 *
 * Anchors are the persisted evidence points used by SyncMap. Text and
 * audio positions must increase monotonically across accepted anchors.
 */
struct Anchor {
    int64_t id = 0;
    /// Absolute audiobook time in seconds.
    double audioSeconds = 0.0;
    /// Node containing the text position.
    int64_t nodeId = -1;
    /// Token index within the node (-1 if at a node boundary).
    int tokenIndex = -1;
    /// Global token index in the canonical text.
    int64_t globalTokenIndex = -1;
    /// Byte offset into canonical display text.
    size_t charOffset = 0;
    double confidence = 0.0;
    AnchorStatus status = AnchorStatus::Tentative;
    int algorithmVersion = 1;
    std::string modelVersion;
    int64_t createdAt = 0;
    int64_t updatedAt = 0;

    /// Returns this anchor's position as TextPosition.
    TextPosition textPosition() const {
        return TextPosition{nodeId, tokenIndex, globalTokenIndex, charOffset};
    }
};

/// Strict ordering of text positions used for monotonicity checks.
bool textPositionLess(const TextPosition& lhs, const TextPosition& rhs);
bool textPositionEqual(const TextPosition& lhs, const TextPosition& rhs);

/** @} */ // group_core_sync
