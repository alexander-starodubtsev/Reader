#pragma once

/**
 * @file
 * @brief Binary-searchable sentence span index.
 * @addtogroup group_core_sync
 * @{
 */

#include "reader/Storage/BookStore.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

/// A sentence node with its token/display span in the canonical text.
struct SentenceSpan {
    int64_t nodeId = 0;
    size_t displayStart = 0;
    size_t displayEnd = 0;
    /// Inclusive global token index of the first token (-1 if the sentence has no tokens).
    int64_t firstToken = -1;
    /// Exclusive global token end (-1 if the sentence has no tokens).
    int64_t endToken = -1;
};

/**
 * @brief Binary-searchable index of sentence boundaries for one book.
 *
 * Sentence nodes are stored in display order, and their display/token spans are
 * monotonic. Mapping a token/byte offset to its sentence therefore uses binary
 * search instead of scanning the book. Callers rebuild the immutable index when
 * text is re-imported.
 */
class SentenceIndex {
  public:
    SentenceIndex() = default;

    /// Builds an index from the canonical text nodes/tokens in a book store.
    static SentenceIndex build(BookStore& store);

    bool empty() const { return spans_.empty(); }
    size_t size() const { return spans_.size(); }
    const std::vector<SentenceSpan>& spans() const { return spans_; }

    /// Sentence containing a global token index.
    std::optional<SentenceSpan> forToken(int64_t globalToken) const;

    /// Sentence containing (or nearest to) a display byte offset.
    std::optional<SentenceSpan> forDisplayOffset(size_t displayOffset) const;

    /// First token of the sentence containing the token (nearest if in a gap).
    std::optional<int64_t> snapToken(int64_t globalToken) const;

  private:
    std::vector<SentenceSpan> spans_;
};

/** @} */ // group_core_sync
