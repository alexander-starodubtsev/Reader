#pragma once

/**
 * @file
 * @brief Canonical text read queries and FTS5 indexed search.
 * @addtogroup group_core_text
 * @{
 */

#include "reader/Storage/BookStore.hpp"
#include "reader/Text/TextModel.hpp"

#include <optional>
#include <string>
#include <vector>

/**
 * @brief Reads canonical text, tokens and the FTS5 index for one book.
 *
 * All read methods take the shared BookStore lock briefly. Search uses
 * the prebuilt FTS5 index and never scans the book text linearly.
 */
class TextStore {
  public:
    explicit TextStore(BookStore& store);

    /// False if no text has been imported yet.
    bool hasDocument() const;

    /// Returns document metadata, if imported.
    std::optional<TextDocument> document() const;

    /// Returns the canonical display text (empty if no document).
    std::string displayText() const;

    /// Returns all nodes in display order.
    std::vector<TextNode> nodes() const;

    /// Returns a single node by id.
    std::optional<TextNode> node(int64_t nodeId) const;

    /// Returns the token range [globalStart, globalEnd) in global order.
    std::vector<TextToken> tokensInRange(int64_t globalStart, int64_t globalEnd) const;

    /// Returns all tokens of a node ordered by tokenIndex.
    std::vector<TextToken> tokensForNode(int64_t nodeId) const;

    /// Returns one token by global index.
    std::optional<TextToken> tokenAtGlobalIndex(int64_t globalIndex) const;

    /// Returns the token covering a display byte offset (or nearest after).
    std::optional<TextToken> tokenAtDisplayOffset(size_t byteOffset) const;

    /// Returns the global token index containing a display byte offset.
    std::optional<int64_t> globalTokenAtDisplayOffset(size_t byteOffset) const;

    /// True if the text schema/index matches current algorithm versions.
    bool isIndexCurrent() const;

    /**
     * @brief Indexed full-text search with paging, snippets and occurrence data.
     *
     * Supports word terms (AND semantics), quoted phrases and prefix
     * matching via `word*` or SearchOptions::prefixLast. Throws
     * std::runtime_error for malformed queries.
     */
    SearchResult search(const std::string& query, const SearchOptions& options = {}) const;

  private:
    BookStore* store_;
};

/// Builds the FTS5 MATCH expression for a query (exposed for tests).
std::string buildFtsQuery(const std::string& query, bool prefixLast = false);

/** @} */ // group_core_text
