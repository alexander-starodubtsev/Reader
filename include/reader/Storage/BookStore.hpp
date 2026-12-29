#pragma once

/**
 * @file
 * @brief Per-book SQLite cache connection and schema migrations.
 * @addtogroup group_core_storage
 * @{
 */

#include <sqlite_modern_cpp.h>

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>

/**
 * @brief Owns the per-book SQLite cache database and its schema migrations.
 *
 * Every book has a self-contained database at `.book_cache/meta.db`.
 * The store handles connection setup (WAL, busy timeout, foreign keys)
 * and migrates the schema forward without destroying existing audio
 * metadata or user progress stored in the legacy `files`/`book_meta`
 * tables.
 *
 * The connection is guarded by an internal recursive mutex. Storage
 * components sharing one BookStore serialize access through lock().
 * Background writers should keep transactions short and must not hold
 * the lock while doing FFmpeg/Whisper work.
 */
class BookStore {
  public:
    /// Current schema version (migrations applied by prepare()).
    static constexpr int kCurrentSchemaVersion = 3;

    explicit BookStore(const std::string& bookDir);
    ~BookStore();

    BookStore(const BookStore&) = delete;
    BookStore& operator=(const BookStore&) = delete;
    BookStore(BookStore&&) noexcept;
    BookStore& operator=(BookStore&&) noexcept;

    /**
     * @brief Opens the database, creates the cache directory and applies migrations.
     *
     * Safe to call multiple times. Throws std::runtime_error on failure.
     */
    void prepare();

    /// True if prepare() succeeded and the database is open.
    bool isOpen() const;

    /// Absolute book directory path.
    const std::string& bookDir() const;

    /// Absolute cache directory path (`<bookDir>/.book_cache`).
    const std::string& cacheDir() const;

    /// Absolute database file path.
    const std::string& dbPath() const;

    /// Current `PRAGMA user_version`.
    int schemaVersion() const;

    using Lock = std::unique_lock<std::recursive_mutex>;

    /// Acquires the connection lock. Hold while using db().
    Lock lock() const;

    /// Underlying SQLite connection. For storage-layer components only.
    sqlite::database& db();

    /// Underlying SQLite connection. For storage-layer components only.
    const sqlite::database& db() const;

    /**
     * @brief Begins an immediate write transaction (caller holds lock()).
     */
    void beginWrite();

    /// Commits the current transaction.
    void commit();

    /// Rolls back the current transaction, ignoring "no transaction" errors.
    void rollback() noexcept;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// Executes schema migrations on an already opened connection.
/// Used by BookStore and by AudioFilesBase so both share one schema.
void migrateBookStoreSchema(sqlite::database& db);

/** @} */ // group_core_storage
