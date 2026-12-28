#pragma once

/**
 * @file
 * @brief Global book registry database and metadata operations.
 * @addtogroup group_app_services
 * @{
 */

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

/// A book registered in the application-wide library registry.
struct LibraryBook {
    int64_t id = 0;
    /// Absolute path of the book directory (contains audio and optionally text files).
    std::string bookDir;
    std::string title;
    std::string author;
    /// Optional absolute path to the imported text source.
    std::string textPath;
    /// Text format hint ("txt", "fb2", "epub"), may be empty for auto-detect.
    std::string textFormat;
    int64_t addedAt = 0;
    int64_t lastOpenedAt = 0;
};

/**
 * @brief Application-wide book registry stored in a small global SQLite database.
 *
 * Per-book derived data (transcripts, anchors, text index, positions) stays in
 * each book's `.book_cache/meta.db`. This registry only stores the list of known
 * books and the metadata needed to show the library and reopen a book without
 * rescanning the whole disk.
 *
 * All methods are thread-safe. The database is opened in WAL mode so UI and
 * background import can access it concurrently.
 */
class LibraryService {
  public:
    /// @param dbPath Path to the global registry database (created if missing).
    explicit LibraryService(const std::string& dbPath);
    ~LibraryService();

    LibraryService(const LibraryService&) = delete;
    LibraryService& operator=(const LibraryService&) = delete;

    /// Opens the database and applies schema migrations. Safe to call repeatedly.
    void prepare();

    /**
     * @brief Registers a book directory or updates its metadata if already known.
     *
     * @param bookDir Existing directory containing the book files.
     * @param title Optional title (defaults to the directory name for new entries).
     * @param author Optional author (kept empty by default).
     * @throws std::runtime_error if the directory does not exist or the DB fails.
     */
    LibraryBook addBook(const std::string& bookDir, const std::string& title = "",
                        const std::string& author = "");

    /// Returns a book by id.
    std::optional<LibraryBook> book(int64_t id) const;

    /// Returns a book by directory path.
    std::optional<LibraryBook> findByDir(const std::string& bookDir) const;

    /// Returns all books, most recently opened first (then most recently added).
    std::vector<LibraryBook> listBooks() const;

    /// Updates editable metadata (title, author) only.
    bool updateMetadata(int64_t id, const std::string& title, const std::string& author);

    /**
     * @brief Associates an imported text source with a book.
     *
     * @param id Library book id.
     * @param textPath Path to the text file (absolute or relative to bookDir).
     * @param format Optional format hint; derived from the extension if empty.
     */
    bool setTextSource(int64_t id, const std::string& textPath, const std::string& format = "");

    /// Marks a book as opened now and returns the updated timestamp.
    int64_t touchOpened(int64_t id);

    /// Removes a book from the registry (does not delete book files or cache).
    bool removeBook(int64_t id);

    int schemaVersion() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/** @} */ // group_app_services
