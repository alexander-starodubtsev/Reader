#pragma once

/**
 * @file
 * @brief TXT/FB2/EPUB import into the canonical text model and FTS5 index.
 * @addtogroup group_core_text
 * @{
 */

#include "reader/Storage/BookStore.hpp"
#include "reader/Text/TextModel.hpp"

#include <string>
#include <string_view>

/**
 * @brief Imports text sources into the canonical text model and FTS5 index.
 *
 * Supported formats:
 *  - `txt` / `text`: plain UTF-8 text (paragraph + sentence parsing)
 *  - `fb2`: FictionBook XML (headings + paragraphs)
 *  - `epub`: EPUB archive (zip + XHTML spine documents)
 *
 * Imports are atomic: nodes, tokens and FTS entries are replaced in a
 * single transaction. Re-importing identical content with the same
 * normalization/tokenizer versions is a no-op.
 */
class TextImporter {
  public:
    explicit TextImporter(BookStore& store);

    /**
     * @brief Reads and imports a file, choosing format from extension or argument.
     *
     * @param path Source file path.
     * @param format Optional explicit format ("txt", "fb2", "epub").
     */
    TextImportResult importFile(const std::string& path, const std::string& format = "");

    /**
     * @brief Imports already-loaded text (txt or fb2).
     */
    TextImportResult importText(const std::string& text, const std::string& format = "txt",
                                const std::string& sourceName = "<memory>");

    /**
     * @brief Imports raw file bytes with explicit format (useful for EPUB).
     */
    TextImportResult importBytes(std::string_view bytes, const std::string& format,
                                 const std::string& sourceName);

  private:
    BookStore* store_;
};

/** @} */ // group_core_text
