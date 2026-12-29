#pragma once

/**
 * @file
 * @brief Shared normalization, tokenization and content hashing.
 * @addtogroup group_core_text
 * @{
 */

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

/**
 * @brief Shared text normalization and tokenization for import, search and ASR.
 *
 * Display text is never modified. All folding happens on a parallel
 * normalized stream while preserving byte offsets back to the display
 * text. Bump the version constants whenever normalization or tokenization
 * changes so derived indexes can be detected as stale.
 */
struct NormalizedToken {
    /// Folded lowercase token text (UTF-8).
    std::string text;
    /// Byte offset of the token start in the original display text.
    size_t displayStart = 0;
    /// Byte offset one past the token end in the original display text.
    size_t displayEnd = 0;
};

class TextNormalizer {
  public:
    static constexpr int kNormalizationVersion = 1;
    static constexpr int kTokenizerVersion = 1;

    /**
     * @brief Decodes/validates UTF-8 and normalizes line endings/BOM.
     *
     * Replaces CRLF/CR with LF and strips a leading UTF-8 BOM. Invalid
     * UTF-8 sequences are replaced with U+FFFD by decode helpers.
     */
    static std::string normalizeDisplay(std::string_view utf8);

    /**
     * @brief Splits display text into normalized tokens with display offsets.
     *
     * Case folds Latin/Cyrillic, maps `ё -> е`, strips common diacritics,
     * maps fullwidth ASCII to ASCII, treats punctuation/hyphens as
     * separators and drops empty tokens.
     */
    static std::vector<NormalizedToken> analyze(std::string_view display);

    /**
     * @brief Returns token texts only.
     */
    static std::vector<std::string> tokenize(std::string_view display);

    /**
     * @brief Returns normalized tokens joined by single spaces.
     */
    static std::string normalize(std::string_view display);

    /**
     * @brief Stable 64-bit content hash (FNV-1a) as lowercase hex.
     */
    static std::string contentHash(std::string_view bytes);

    /**
     * @brief Folds a single already-tokenized word into normalized form.
     */
    static std::string normalizeWord(std::string_view word);

    /// True if display contains only whitespace characters.
    static bool isBlank(std::string_view utf8);
};

/** @} */ // group_core_text
