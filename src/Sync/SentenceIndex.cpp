#include "reader/Sync/SentenceIndex.hpp"

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

SentenceIndex SentenceIndex::build(BookStore& store) {
    SentenceIndex index;
    auto lock = store.lock();
    auto& db = store.db();
    db << "SELECT n.id, n.display_start, n.display_end, MIN(t.global_index), "
          "MAX(t.global_index) + 1, COUNT(t.global_index) FROM text_nodes n "
          "LEFT JOIN tokens t ON t.node_id = n.id "
          "WHERE n.kind = 4 "
          "GROUP BY n.id "
          "ORDER BY n.order_index;" >>
        [&](int64_t nodeId, int64_t displayStart, int64_t displayEnd, int64_t firstToken,
            int64_t endToken, int64_t tokenCount) {
            if (tokenCount <= 0) {
                return;
            }
            SentenceSpan span;
            span.nodeId = nodeId;
            span.displayStart = static_cast<size_t>(std::max<int64_t>(0, displayStart));
            span.displayEnd = static_cast<size_t>(std::max<int64_t>(0, displayEnd));
            span.firstToken = firstToken;
            span.endToken = endToken;
            index.spans_.push_back(span);
        };
    return index;
}

std::optional<SentenceSpan> SentenceIndex::forToken(int64_t globalToken) const {
    if (spans_.empty() || globalToken < 0) {
        return std::nullopt;
    }
    auto it = std::lower_bound(
        spans_.begin(), spans_.end(), globalToken,
        [](const SentenceSpan& span, int64_t token) { return span.endToken <= token; });
    if (it != spans_.end() && it->firstToken <= globalToken && globalToken < it->endToken) {
        return *it;
    }
    // Nearest sentence if the token falls between sentence boundaries.
    if (it == spans_.end()) {
        return spans_.back();
    }
    return *it;
}

std::optional<SentenceSpan> SentenceIndex::forDisplayOffset(size_t displayOffset) const {
    if (spans_.empty()) {
        return std::nullopt;
    }
    auto it = std::lower_bound(
        spans_.begin(), spans_.end(), displayOffset,
        [](const SentenceSpan& span, size_t offset) { return span.displayEnd <= offset; });
    if (it == spans_.end()) {
        return spans_.back();
    }
    return *it;
}

std::optional<int64_t> SentenceIndex::snapToken(int64_t globalToken) const {
    const auto span = forToken(globalToken);
    if (!span.has_value() || span->firstToken < 0) {
        return std::nullopt;
    }
    return span->firstToken;
}
