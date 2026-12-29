#include "reader/Text/TextStore.hpp"

#include "reader/Text/TextNormalizer.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

struct QueryUnit {
    bool phrase = false;
    std::vector<std::string> tokens;
    bool prefix = false;
};

std::vector<QueryUnit> parseQuery(const std::string& query, bool prefixLast) {
    std::vector<QueryUnit> units;
    std::string unquoted;
    size_t i = 0;

    auto flushUnquoted = [&]() {
        std::string trimmed = unquoted;
        unquoted.clear();
        if (TextNormalizer::isBlank(trimmed)) {
            return;
        }
        // Split by whitespace so explicit trailing '*' can apply per chunk.
        size_t pos = 0;
        while (pos < trimmed.size()) {
            while (pos < trimmed.size() &&
                   std::isspace(static_cast<unsigned char>(trimmed[pos])) != 0) {
                ++pos;
            }
            if (pos >= trimmed.size()) {
                break;
            }
            size_t end = pos;
            while (end < trimmed.size() &&
                   std::isspace(static_cast<unsigned char>(trimmed[end])) == 0) {
                ++end;
            }
            std::string chunk = trimmed.substr(pos, end - pos);
            pos = end;
            bool chunkPrefix = false;
            if (!chunk.empty() && chunk.back() == '*') {
                chunkPrefix = true;
                chunk.pop_back();
            }
            auto tokens = TextNormalizer::tokenize(chunk);
            for (size_t t = 0; t < tokens.size(); ++t) {
                QueryUnit unit;
                unit.phrase = false;
                unit.tokens.push_back(std::move(tokens[t]));
                unit.prefix = chunkPrefix && t + 1 == tokens.size();
                units.push_back(std::move(unit));
            }
        }
    };

    while (i < query.size()) {
        if (query[i] == '"') {
            flushUnquoted();
            ++i;
            std::string phraseContent;
            bool closed = false;
            while (i < query.size()) {
                if (query[i] == '"') {
                    if (i + 1 < query.size() && query[i + 1] == '"') {
                        phraseContent.push_back('"');
                        i += 2;
                        continue;
                    }
                    ++i;
                    closed = true;
                    break;
                }
                phraseContent.push_back(query[i]);
                ++i;
            }
            if (!closed) {
                throw std::runtime_error("TextStore: unterminated quoted phrase in query");
            }
            bool phrasePrefix = false;
            if (i < query.size() && query[i] == '*') {
                phrasePrefix = true;
                ++i;
            }
            auto tokens = TextNormalizer::tokenize(phraseContent);
            if (!tokens.empty()) {
                QueryUnit unit;
                unit.phrase = true;
                unit.tokens = std::move(tokens);
                unit.prefix = phrasePrefix;
                units.push_back(std::move(unit));
            }
        } else {
            unquoted.push_back(query[i]);
            ++i;
        }
    }
    flushUnquoted();

    if (prefixLast && !units.empty()) {
        units.back().prefix = true;
    }
    return units;
}

std::string quoteFtsTerm(const std::string& term) {
    std::string out = "\"";
    for (char c : term) {
        if (c == '"') {
            out += "\"\"";
        } else {
            out.push_back(c);
        }
    }
    out.push_back('"');
    return out;
}

std::string makeFtsExpression(const std::vector<QueryUnit>& units) {
    std::string expression;
    for (size_t i = 0; i < units.size(); ++i) {
        if (i != 0) {
            expression += " AND ";
        }
        const auto& unit = units[i];
        if (unit.phrase) {
            std::string phrase;
            for (size_t t = 0; t < unit.tokens.size(); ++t) {
                if (t != 0) {
                    phrase.push_back(' ');
                }
                phrase += unit.tokens[t];
            }
            expression += quoteFtsTerm(phrase);
            if (unit.prefix) {
                expression.push_back('*');
            }
        } else {
            expression += quoteFtsTerm(unit.tokens.front());
            if (unit.prefix) {
                expression.push_back('*');
            }
        }
    }
    return expression;
}

bool tokenMatches(const TextToken& token, const std::string& term, bool prefix) {
    if (!prefix) {
        return token.text == term;
    }
    return token.text.size() >= term.size() && token.text.compare(0, term.size(), term) == 0;
}

bool sequenceMatches(const std::vector<TextToken>& tokens, size_t start, const QueryUnit& unit) {
    if (start + unit.tokens.size() > tokens.size()) {
        return false;
    }
    for (size_t k = 0; k < unit.tokens.size(); ++k) {
        const bool isLast = k + 1 == unit.tokens.size();
        const bool prefix = isLast && unit.prefix;
        if (!tokenMatches(tokens[start + k], unit.tokens[k], prefix)) {
            return false;
        }
    }
    return true;
}

size_t adjustUtf8Start(const std::string& text, size_t start) {
    while (start > 0 && start < text.size() &&
           (static_cast<unsigned char>(text[start]) & 0xC0) == 0x80) {
        --start;
    }
    return start;
}

size_t adjustUtf8End(const std::string& text, size_t end) {
    while (end < text.size() && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) {
        ++end;
    }
    return end;
}

std::string makeSnippet(const std::string& text, size_t localStart, size_t localEnd,
                        size_t radius) {
    size_t start = localStart > radius ? localStart - radius : 0;
    size_t end = std::min(text.size(), localEnd + radius);
    start = adjustUtf8Start(text, start);
    end = adjustUtf8End(text, end);

    std::string snippet;
    if (start > 0) {
        snippet += "...";
    }
    for (size_t i = start; i < end; ++i) {
        const char c = text[i];
        if (c == '\n' || c == '\r' || c == '\t') {
            snippet.push_back(' ');
        } else {
            snippet.push_back(c);
        }
    }
    if (end < text.size()) {
        snippet += "...";
    }
    return snippet;
}

TextNode readNode(sqlite::database& db, int64_t nodeId) {
    TextNode node;
    bool found = false;
    db << "SELECT id, document_id, parent_id, order_index, kind, depth, display_text, "
          "normalized_text, display_start, display_end FROM text_nodes WHERE id = ?;"
       << nodeId >>
        [&](int64_t id, int64_t documentId, int64_t parentId, int orderIndex, int kind, int depth,
            std::string displayText, std::string normalizedText, int64_t displayStart,
            int64_t displayEnd) {
            node.id = id;
            node.documentId = documentId;
            node.parentId = parentId;
            node.orderIndex = orderIndex;
            node.kind = textNodeKindFromCode(kind);
            node.depth = depth;
            node.displayText = std::move(displayText);
            node.normalizedText = std::move(normalizedText);
            node.displayStart = static_cast<size_t>(displayStart);
            node.displayEnd = static_cast<size_t>(displayEnd);
            found = true;
        };
    if (!found) {
        throw std::runtime_error("TextStore: node " + std::to_string(nodeId) + " not found");
    }
    return node;
}

std::vector<TextToken> readTokensForNode(sqlite::database& db, int64_t nodeId) {
    std::vector<TextToken> tokens;
    db << "SELECT id, node_id, token_index, global_index, text, display_start, display_end, "
          "normalized_start, normalized_end FROM tokens WHERE node_id = ? ORDER BY token_index;"
       << nodeId >>
        [&](int64_t id, int64_t tokenNodeId, int tokenIndex, int64_t globalIndex, std::string text,
            int64_t displayStart, int64_t displayEnd, int64_t normStart, int64_t normEnd) {
            TextToken token;
            token.id = id;
            token.nodeId = tokenNodeId;
            token.tokenIndex = tokenIndex;
            token.globalIndex = globalIndex;
            token.text = std::move(text);
            token.displayStart = static_cast<size_t>(displayStart);
            token.displayEnd = static_cast<size_t>(displayEnd);
            token.normalizedStart = static_cast<size_t>(normStart);
            token.normalizedEnd = static_cast<size_t>(normEnd);
            tokens.push_back(std::move(token));
        };
    return tokens;
}

} // namespace

std::string textNodeKindName(TextNodeKind kind) {
    switch (kind) {
    case TextNodeKind::Document:
        return "document";
    case TextNodeKind::Chapter:
        return "chapter";
    case TextNodeKind::Heading:
        return "heading";
    case TextNodeKind::Paragraph:
        return "paragraph";
    case TextNodeKind::Sentence:
        return "sentence";
    }
    return "paragraph";
}

TextNodeKind textNodeKindFromCode(int code) {
    switch (code) {
    case 0:
        return TextNodeKind::Document;
    case 1:
        return TextNodeKind::Chapter;
    case 2:
        return TextNodeKind::Heading;
    case 3:
        return TextNodeKind::Paragraph;
    case 4:
    default:
        return TextNodeKind::Sentence;
    }
}

std::string buildFtsQuery(const std::string& query, bool prefixLast) {
    return makeFtsExpression(parseQuery(query, prefixLast));
}

TextStore::TextStore(BookStore& store) : store_(&store) {}

bool TextStore::hasDocument() const { return document().has_value(); }

std::optional<TextDocument> TextStore::document() const {
    auto lock = store_->lock();
    auto& db = store_->db();
    std::optional<TextDocument> result;
    db << "SELECT id, source_path, source_format, content_hash, import_version, "
          "normalization_version, tokenizer_version, node_count, token_count, "
          "length(CAST(display_text AS BLOB)), created_at, updated_at "
          "FROM text_documents WHERE id = 1;" >>
        [&](int64_t id, std::string sourcePath, std::string sourceFormat, std::string contentHash,
            int importVersion, int normalizationVersion, int tokenizerVersion, int64_t nodeCount,
            int64_t tokenCount, int64_t displayLength, int64_t createdAt, int64_t updatedAt) {
            TextDocument doc;
            doc.id = id;
            doc.sourcePath = std::move(sourcePath);
            doc.sourceFormat = std::move(sourceFormat);
            doc.contentHash = std::move(contentHash);
            doc.importVersion = importVersion;
            doc.normalizationVersion = normalizationVersion;
            doc.tokenizerVersion = tokenizerVersion;
            doc.nodeCount = nodeCount;
            doc.tokenCount = tokenCount;
            doc.displayLength = static_cast<size_t>(displayLength);
            doc.createdAt = createdAt;
            doc.updatedAt = updatedAt;
            result = std::move(doc);
        };
    return result;
}

std::string TextStore::displayText() const {
    auto lock = store_->lock();
    auto& db = store_->db();
    std::string result;
    db << "SELECT display_text FROM text_documents WHERE id = 1;" >>
        [&](std::string text) { result = std::move(text); };
    return result;
}

std::vector<TextNode> TextStore::nodes() const {
    auto lock = store_->lock();
    auto& db = store_->db();
    std::vector<TextNode> result;
    db << "SELECT id, document_id, parent_id, order_index, kind, depth, display_text, "
          "normalized_text, display_start, display_end FROM text_nodes ORDER BY order_index;" >>
        [&](int64_t id, int64_t documentId, int64_t parentId, int orderIndex, int kind, int depth,
            std::string displayText, std::string normalizedText, int64_t displayStart,
            int64_t displayEnd) {
            TextNode node;
            node.id = id;
            node.documentId = documentId;
            node.parentId = parentId;
            node.orderIndex = orderIndex;
            node.kind = textNodeKindFromCode(kind);
            node.depth = depth;
            node.displayText = std::move(displayText);
            node.normalizedText = std::move(normalizedText);
            node.displayStart = static_cast<size_t>(displayStart);
            node.displayEnd = static_cast<size_t>(displayEnd);
            result.push_back(std::move(node));
        };
    return result;
}

std::optional<TextNode> TextStore::node(int64_t nodeId) const {
    auto lock = store_->lock();
    auto& db = store_->db();
    std::optional<TextNode> result;
    db << "SELECT id, document_id, parent_id, order_index, kind, depth, display_text, "
          "normalized_text, display_start, display_end FROM text_nodes WHERE id = ?;"
       << nodeId >>
        [&](int64_t id, int64_t documentId, int64_t parentId, int orderIndex, int kind, int depth,
            std::string displayText, std::string normalizedText, int64_t displayStart,
            int64_t displayEnd) {
            TextNode node;
            node.id = id;
            node.documentId = documentId;
            node.parentId = parentId;
            node.orderIndex = orderIndex;
            node.kind = textNodeKindFromCode(kind);
            node.depth = depth;
            node.displayText = std::move(displayText);
            node.normalizedText = std::move(normalizedText);
            node.displayStart = static_cast<size_t>(displayStart);
            node.displayEnd = static_cast<size_t>(displayEnd);
            result = std::move(node);
        };
    return result;
}

std::vector<TextToken> TextStore::tokensInRange(int64_t globalStart, int64_t globalEnd) const {
    auto lock = store_->lock();
    auto& db = store_->db();
    std::vector<TextToken> result;
    if (globalEnd <= globalStart) {
        return result;
    }
    db << "SELECT id, node_id, token_index, global_index, text, display_start, display_end, "
          "normalized_start, normalized_end FROM tokens WHERE global_index >= ? AND "
          "global_index < ? ORDER BY global_index;"
       << globalStart << globalEnd >>
        [&](int64_t id, int64_t nodeId, int tokenIndex, int64_t globalIndex, std::string text,
            int64_t displayStart, int64_t displayEnd, int64_t normStart, int64_t normEnd) {
            TextToken token;
            token.id = id;
            token.nodeId = nodeId;
            token.tokenIndex = tokenIndex;
            token.globalIndex = globalIndex;
            token.text = std::move(text);
            token.displayStart = static_cast<size_t>(displayStart);
            token.displayEnd = static_cast<size_t>(displayEnd);
            token.normalizedStart = static_cast<size_t>(normStart);
            token.normalizedEnd = static_cast<size_t>(normEnd);
            result.push_back(std::move(token));
        };
    return result;
}

std::vector<TextToken> TextStore::tokensForNode(int64_t nodeId) const {
    auto lock = store_->lock();
    return readTokensForNode(store_->db(), nodeId);
}

std::optional<TextToken> TextStore::tokenAtGlobalIndex(int64_t globalIndex) const {
    auto lock = store_->lock();
    auto& db = store_->db();
    std::optional<TextToken> result;
    db << "SELECT id, node_id, token_index, global_index, text, display_start, display_end, "
          "normalized_start, normalized_end FROM tokens WHERE global_index = ?;"
       << globalIndex >>
        [&](int64_t id, int64_t nodeId, int tokenIndex, int64_t globalIdx, std::string text,
            int64_t displayStart, int64_t displayEnd, int64_t normStart, int64_t normEnd) {
            TextToken token;
            token.id = id;
            token.nodeId = nodeId;
            token.tokenIndex = tokenIndex;
            token.globalIndex = globalIdx;
            token.text = std::move(text);
            token.displayStart = static_cast<size_t>(displayStart);
            token.displayEnd = static_cast<size_t>(displayEnd);
            token.normalizedStart = static_cast<size_t>(normStart);
            token.normalizedEnd = static_cast<size_t>(normEnd);
            result = std::move(token);
        };
    return result;
}

std::optional<TextToken> TextStore::tokenAtDisplayOffset(size_t byteOffset) const {
    auto lock = store_->lock();
    auto& db = store_->db();
    std::optional<TextToken> result;
    db << "SELECT id, node_id, token_index, global_index, text, display_start, display_end, "
          "normalized_start, normalized_end FROM tokens WHERE display_end > ? "
          "ORDER BY display_start LIMIT 1;"
       << static_cast<int64_t>(byteOffset) >>
        [&](int64_t id, int64_t nodeId, int tokenIndex, int64_t globalIndex, std::string text,
            int64_t displayStart, int64_t displayEnd, int64_t normStart, int64_t normEnd) {
            TextToken token;
            token.id = id;
            token.nodeId = nodeId;
            token.tokenIndex = tokenIndex;
            token.globalIndex = globalIndex;
            token.text = std::move(text);
            token.displayStart = static_cast<size_t>(displayStart);
            token.displayEnd = static_cast<size_t>(displayEnd);
            token.normalizedStart = static_cast<size_t>(normStart);
            token.normalizedEnd = static_cast<size_t>(normEnd);
            result = std::move(token);
        };
    return result;
}

std::optional<int64_t> TextStore::globalTokenAtDisplayOffset(size_t byteOffset) const {
    auto token = tokenAtDisplayOffset(byteOffset);
    if (!token.has_value()) {
        return std::nullopt;
    }
    return token->globalIndex;
}

bool TextStore::isIndexCurrent() const {
    auto doc = document();
    if (!doc.has_value()) {
        return false;
    }
    return doc->normalizationVersion == TextNormalizer::kNormalizationVersion &&
           doc->tokenizerVersion == TextNormalizer::kTokenizerVersion && doc->importVersion == 1;
}

SearchResult TextStore::search(const std::string& query, const SearchOptions& options) const {
    SearchResult result;
    result.query = query;
    const auto units = parseQuery(query, options.prefixLast);
    result.ftsQuery = makeFtsExpression(units);
    if (result.ftsQuery.empty()) {
        return result;
    }

    const int limit = std::max(0, options.limit);
    const int offset = std::max(0, options.offset);

    auto lock = store_->lock();
    auto& db = store_->db();

    // Validate query and compute total match count.
    db << "SELECT COUNT(*) FROM search_fts WHERE search_fts MATCH ?;" << result.ftsQuery >>
        [&](int64_t count) { result.totalMatches = count; };
    if (result.totalMatches == 0 || limit == 0) {
        result.hasMore = result.totalMatches > 0 && limit == 0;
        return result;
    }

    std::vector<std::pair<int64_t, double>> rows;
    const std::string sql =
        options.sort == SearchSort::Relevance
            ? "SELECT rowid, bm25(search_fts) FROM search_fts WHERE search_fts MATCH ? "
              "ORDER BY bm25(search_fts), rowid LIMIT ? OFFSET ?;"
            : "SELECT rowid, bm25(search_fts) FROM search_fts WHERE search_fts MATCH ? "
              "ORDER BY rowid LIMIT ? OFFSET ?;";
    db << sql << result.ftsQuery << (limit + 1) << offset >>
        [&](int64_t rowId, double score) { rows.emplace_back(rowId, score); };

    if (static_cast<int>(rows.size()) > limit) {
        result.hasMore = true;
        rows.resize(static_cast<size_t>(limit));
    }

    for (const auto& [nodeId, score] : rows) {
        try {
            TextNode node = readNode(db, nodeId);
            auto tokens = readTokensForNode(db, nodeId);

            size_t matchIndex = tokens.size();
            const TextToken* matchedToken = nullptr;
            for (size_t idx = 0; idx < tokens.size() && matchIndex == tokens.size(); ++idx) {
                for (const auto& unit : units) {
                    if (unit.phrase) {
                        if (sequenceMatches(tokens, idx, unit)) {
                            matchIndex = idx;
                            matchedToken = &tokens[idx];
                            break;
                        }
                    } else if (tokenMatches(tokens[idx], unit.tokens.front(), unit.prefix)) {
                        matchIndex = idx;
                        matchedToken = &tokens[idx];
                        break;
                    }
                }
            }
            if (matchedToken == nullptr && !tokens.empty()) {
                matchedToken = &tokens.front();
            }

            SearchHit hit;
            hit.nodeId = nodeId;
            hit.documentId = node.documentId;
            hit.kind = node.kind;
            hit.displayText = node.displayText;
            hit.score = score;
            if (matchedToken != nullptr) {
                const size_t matchDisplayStart = matchedToken->displayStart;
                const size_t matchDisplayEnd = matchedToken->displayEnd;
                hit.tokenIndex = matchedToken->tokenIndex;
                hit.globalTokenIndex = matchedToken->globalIndex;
                hit.displayStart = matchDisplayStart;
                hit.displayEnd = matchDisplayEnd;
                const size_t localStart = matchDisplayStart >= node.displayStart
                                              ? matchDisplayStart - node.displayStart
                                              : 0;
                const size_t localEnd = matchDisplayEnd >= node.displayStart
                                            ? matchDisplayEnd - node.displayStart
                                            : localStart;
                hit.nodeDisplayStart = localStart;
                hit.nodeDisplayEnd = localEnd;
                hit.snippet =
                    makeSnippet(node.displayText, localStart, localEnd, options.snippetRadius);
            } else {
                hit.snippet = makeSnippet(node.displayText, 0, 0, options.snippetRadius);
            }
            result.hits.push_back(std::move(hit));
        } catch (const std::exception&) {
            // Index row without a live node (should not happen for committed versions).
            continue;
        }
    }
    return result;
}
