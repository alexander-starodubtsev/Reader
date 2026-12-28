#pragma once

/**
 * @file
 * @brief Canonical document, node, token, position and search result types.
 * @addtogroup group_core_text
 * @{
 */

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

/// Kinds of nodes stored in the canonical text hierarchy.
enum class TextNodeKind : std::uint8_t {
    Document = 0,
    Chapter = 1,
    Heading = 2,
    Paragraph = 3,
    Sentence = 4,
};

/// Converts a node kind to/from its persisted integer code.
std::string textNodeKindName(TextNodeKind kind);
TextNodeKind textNodeKindFromCode(int code);

/// Parsed book metadata and aggregate counts.
struct TextDocument {
    int64_t id = 1;
    std::string sourcePath;
    std::string sourceFormat;
    std::string contentHash;
    int importVersion = 1;
    int normalizationVersion = 1;
    int tokenizerVersion = 1;
    int64_t createdAt = 0;
    int64_t updatedAt = 0;
    int64_t nodeCount = 0;
    int64_t tokenCount = 0;
    size_t displayLength = 0;
};

/// A node in the canonical text hierarchy (chapter/heading/paragraph/sentence).
struct TextNode {
    int64_t id = 0;
    int64_t documentId = 1;
    int64_t parentId = 0;
    int orderIndex = 0;
    TextNodeKind kind = TextNodeKind::Paragraph;
    int depth = 0;
    std::string displayText;
    std::string normalizedText;
    /// Byte offsets into the canonical display text.
    size_t displayStart = 0;
    size_t displayEnd = 0;
};

/// A normalized token occurrence with spans in display and normalized text.
struct TextToken {
    int64_t id = 0;
    int64_t nodeId = 0;
    int tokenIndex = 0;
    int64_t globalIndex = 0;
    std::string text;
    /// Byte offsets into the canonical display text.
    size_t displayStart = 0;
    size_t displayEnd = 0;
    /// Byte offsets into the owning node's normalized text.
    size_t normalizedStart = 0;
    size_t normalizedEnd = 0;
};

/// A text position used by anchors and SyncMap.
struct TextPosition {
    int64_t nodeId = -1;
    int tokenIndex = -1;
    int64_t globalTokenIndex = -1;
    /// Byte offset into canonical display text.
    size_t charOffset = 0;

    bool operator==(const TextPosition& other) const = default;
};

/// Result of a text import operation.
struct TextImportResult {
    bool imported = false;
    bool unchanged = false;
    std::string contentHash;
    int64_t nodeCount = 0;
    int64_t tokenCount = 0;
    size_t displayLength = 0;
};

/// Search result ordering.
enum class SearchSort : std::uint8_t {
    TextOrder,
    Relevance,
};

/// Options controlling indexed search.
struct SearchOptions {
    /// Maximum number of hits returned.
    int limit = 50;
    /// Offset into the ordered result list.
    int offset = 0;
    /// Treat the last query term as a prefix (`word*`).
    bool prefixLast = false;
    /// Sort by BM25 relevance instead of text position.
    SearchSort sort = SearchSort::TextOrder;
    /// Number of display bytes of context around the match in snippets.
    size_t snippetRadius = 48;
};

/// A single search hit mapped back to a node/token and display span.
struct SearchHit {
    int64_t nodeId = 0;
    int64_t documentId = 1;
    int tokenIndex = -1;
    int64_t globalTokenIndex = -1;
    /// Match span in canonical display text (UTF-8 byte offsets).
    size_t displayStart = 0;
    size_t displayEnd = 0;
    /// UTF-8 byte offsets inside the node's display text.
    size_t nodeDisplayStart = 0;
    size_t nodeDisplayEnd = 0;
    std::string snippet;
    std::string displayText;
    TextNodeKind kind = TextNodeKind::Sentence;
    double score = 0.0;
};

/// Paged search result.
struct SearchResult {
    std::string query;
    std::string ftsQuery;
    std::vector<SearchHit> hits;
    int64_t totalMatches = 0;
    bool hasMore = false;
};

/** @} */ // group_core_text
