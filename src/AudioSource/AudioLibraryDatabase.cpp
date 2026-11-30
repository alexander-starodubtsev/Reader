#include "reader/audio/AudioLibraryDatabase.hpp"
#include <memory>
#include <sqlite3.h>
#include <stdexcept>

class AudioLibraryDatabase::Impl {
  public:
    sqlite3* db = nullptr;

    explicit Impl(const std::string& dbPath) {
        if (sqlite3_open(dbPath.c_str(), &db) != SQLITE_OK) {
            throw std::runtime_error("Failed to open SQLite database: " + dbPath);
        }

        // Performance & safety optimizations for SQLite
        execute("PRAGMA foreign_keys = ON;");
        execute("PRAGMA journal_mode = WAL;");
        execute("PRAGMA synchronous = NORMAL;");

        createTables();
    }

    ~Impl() {
        if (db) {
            sqlite3_close(db);
        }
    }

    void execute(const std::string& query) {
        char* errMsg = nullptr;
        if (sqlite3_exec(db, query.c_str(), nullptr, nullptr, &errMsg) != SQLITE_OK) {
            std::string err = errMsg ? errMsg : "unknown";
            sqlite3_free(errMsg);
            throw std::runtime_error("SQLite error: " + err);
        }
    }

    void createTables() {
        const char* schema = R"(
            CREATE TABLE IF NOT EXISTS books (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                path TEXT NOT NULL UNIQUE,
                total_duration_samples INTEGER NOT NULL DEFAULT 0,
                file_count INTEGER NOT NULL DEFAULT 0,
                updated_at INTEGER NOT NULL
            );
            CREATE TABLE IF NOT EXISTS audio_files (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                book_id INTEGER NOT NULL,
                path TEXT NOT NULL,
                file_order INTEGER NOT NULL,
                duration_samples INTEGER NOT NULL,
                start_sample INTEGER NOT NULL,
                end_sample INTEGER NOT NULL,
                file_size INTEGER NOT NULL,
                modified_at INTEGER NOT NULL,
                UNIQUE(book_id, file_order),
                UNIQUE(book_id, path),
                FOREIGN KEY(book_id) REFERENCES books(id) ON DELETE CASCADE
            );
            CREATE INDEX IF NOT EXISTS idx_audio_files_timeline
            ON audio_files(book_id, start_sample, end_sample);
        )";
        execute(schema);
    }
};

AudioLibraryDatabase::AudioLibraryDatabase(const std::string& dbPath)
    : pImpl(std::make_unique<Impl>(dbPath)) {}

AudioLibraryDatabase::~AudioLibraryDatabase() = default;

void AudioLibraryDatabase::beginTransaction() { pImpl->execute("BEGIN TRANSACTION;"); }

void AudioLibraryDatabase::commitTransaction() { pImpl->execute("COMMIT;"); }

void AudioLibraryDatabase::rollbackTransaction() { pImpl->execute("ROLLBACK;"); }

std::optional<BookRecord> AudioLibraryDatabase::findBook(const std::string& path) {
    sqlite3_stmt* stmt = nullptr;
    const char* sql = "SELECT id, path, total_duration_samples, file_count, updated_at FROM books "
                      "WHERE path = ?;";
    if (sqlite3_prepare_v2(pImpl->db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        throw std::runtime_error("Failed to prepare findBook statement");
    }
    sqlite3_bind_text(stmt, 1, path.c_str(), -1, SQLITE_STATIC);

    std::optional<BookRecord> result;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        BookRecord r;
        r.id = sqlite3_column_int64(stmt, 0);
        r.path = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
        r.totalDurationSamples = sqlite3_column_int64(stmt, 2);
        r.fileCount = sqlite3_column_int64(stmt, 3);
        r.updatedAt = sqlite3_column_int64(stmt, 4);
        result = r;
    }
    sqlite3_finalize(stmt);
    return result;
}

int64_t AudioLibraryDatabase::insertBook(const std::string& path, int64_t totalDuration,
                                         int64_t fileCount, int64_t updatedAt) {
    sqlite3_stmt* stmt = nullptr;
    const char* sql = "INSERT INTO books(path, total_duration_samples, file_count, updated_at) "
                      "VALUES(?, ?, ?, ?);";
    if (sqlite3_prepare_v2(pImpl->db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        throw std::runtime_error("Failed to prepare insertBook statement");
    }
    sqlite3_bind_text(stmt, 1, path.c_str(), -1, SQLITE_STATIC);
    sqlite3_bind_int64(stmt, 2, totalDuration);
    sqlite3_bind_int64(stmt, 3, fileCount);
    sqlite3_bind_int64(stmt, 4, updatedAt);

    if (sqlite3_step(stmt) != SQLITE_DONE) {
        sqlite3_finalize(stmt);
        throw std::runtime_error("Failed to execute insertBook");
    }
    int64_t id = sqlite3_last_insert_rowid(pImpl->db);
    sqlite3_finalize(stmt);
    return id;
}

void AudioLibraryDatabase::updateBook(int64_t bookId, int64_t totalDuration, int64_t fileCount,
                                      int64_t updatedAt) {
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "UPDATE books SET total_duration_samples = ?, file_count = ?, updated_at = ? WHERE id = ?;";
    if (sqlite3_prepare_v2(pImpl->db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        throw std::runtime_error("Failed to prepare updateBook statement");
    }
    sqlite3_bind_int64(stmt, 1, totalDuration);
    sqlite3_bind_int64(stmt, 2, fileCount);
    sqlite3_bind_int64(stmt, 3, updatedAt);
    sqlite3_bind_int64(stmt, 4, bookId);

    sqlite3_step(stmt);
    sqlite3_finalize(stmt);
}

std::vector<AudioFileRecord> AudioLibraryDatabase::getFilesForBook(int64_t bookId) {
    sqlite3_stmt* stmt = nullptr;
    const char* sql = "SELECT id, book_id, path, file_order, duration_samples, start_sample, "
                      "end_sample, file_size, modified_at "
                      "FROM audio_files WHERE book_id = ? ORDER BY file_order;";
    if (sqlite3_prepare_v2(pImpl->db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        throw std::runtime_error("Failed to prepare getFilesForBook statement");
    }
    sqlite3_bind_int64(stmt, 1, bookId);

    std::vector<AudioFileRecord> files;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        AudioFileRecord f;
        f.id = sqlite3_column_int64(stmt, 0);
        f.bookId = sqlite3_column_int64(stmt, 1);
        f.path = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2));
        f.fileOrder = sqlite3_column_int64(stmt, 3);
        f.durationSamples = sqlite3_column_int64(stmt, 4);
        f.startSample = sqlite3_column_int64(stmt, 5);
        f.endSample = sqlite3_column_int64(stmt, 6);
        f.fileSize = sqlite3_column_int64(stmt, 7);
        f.modifiedAt = sqlite3_column_int64(stmt, 8);
        files.push_back(f);
    }
    sqlite3_finalize(stmt);
    return files;
}

void AudioLibraryDatabase::insertFile(const AudioFileRecord& file) {
    sqlite3_stmt* stmt = nullptr;
    const char* sql = "INSERT INTO audio_files(book_id, path, file_order, duration_samples, "
                      "start_sample, end_sample, file_size, modified_at) "
                      "VALUES(?, ?, ?, ?, ?, ?, ?, ?);";
    if (sqlite3_prepare_v2(pImpl->db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        throw std::runtime_error("Failed to prepare insertFile statement");
    }
    sqlite3_bind_int64(stmt, 1, file.bookId);
    sqlite3_bind_text(stmt, 2, file.path.c_str(), -1, SQLITE_STATIC);
    sqlite3_bind_int64(stmt, 3, file.fileOrder);
    sqlite3_bind_int64(stmt, 4, file.durationSamples);
    sqlite3_bind_int64(stmt, 5, file.startSample);
    sqlite3_bind_int64(stmt, 6, file.endSample);
    sqlite3_bind_int64(stmt, 7, file.fileSize);
    sqlite3_bind_int64(stmt, 8, file.modifiedAt);

    if (sqlite3_step(stmt) != SQLITE_DONE) {
        sqlite3_finalize(stmt);
        throw std::runtime_error("Failed to execute insertFile");
    }
    sqlite3_finalize(stmt);
}

void AudioLibraryDatabase::updateFile(const AudioFileRecord& file) {
    sqlite3_stmt* stmt = nullptr;
    const char* sql = "UPDATE audio_files SET file_order = ?, duration_samples = ?, start_sample = "
                      "?, end_sample = ?, "
                      "file_size = ?, modified_at = ? WHERE id = ?;";
    if (sqlite3_prepare_v2(pImpl->db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        throw std::runtime_error("Failed to prepare updateFile statement");
    }
    sqlite3_bind_int64(stmt, 1, file.fileOrder);
    sqlite3_bind_int64(stmt, 2, file.durationSamples);
    sqlite3_bind_int64(stmt, 3, file.startSample);
    sqlite3_bind_int64(stmt, 4, file.endSample);
    sqlite3_bind_int64(stmt, 5, file.fileSize);
    sqlite3_bind_int64(stmt, 6, file.modifiedAt);
    sqlite3_bind_int64(stmt, 7, file.id);

    sqlite3_step(stmt);
    sqlite3_finalize(stmt);
}

void AudioLibraryDatabase::deleteFile(int64_t fileId) {
    sqlite3_stmt* stmt = nullptr;
    const char* sql = "DELETE FROM audio_files WHERE id = ?;";
    if (sqlite3_prepare_v2(pImpl->db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        throw std::runtime_error("Failed to prepare deleteFile statement");
    }
    sqlite3_bind_int64(stmt, 1, fileId);
    sqlite3_step(stmt);
    sqlite3_finalize(stmt);
}

std::vector<AudioFileRecord> AudioLibraryDatabase::findFilesIntersecting(int64_t bookId,
                                                                         int64_t startSample,
                                                                         int64_t endSample) {
    sqlite3_stmt* stmt = nullptr;
    const char* sql = "SELECT id, book_id, path, file_order, duration_samples, start_sample, "
                      "end_sample, file_size, modified_at "
                      "FROM audio_files WHERE book_id = ? AND end_sample > ? AND start_sample < ? "
                      "ORDER BY file_order;";
    if (sqlite3_prepare_v2(pImpl->db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        throw std::runtime_error("Failed to prepare findFilesIntersecting statement");
    }
    sqlite3_bind_int64(stmt, 1, bookId);
    sqlite3_bind_int64(stmt, 2, startSample);
    sqlite3_bind_int64(stmt, 3, endSample);

    std::vector<AudioFileRecord> files;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        AudioFileRecord f;
        f.id = sqlite3_column_int64(stmt, 0);
        f.bookId = sqlite3_column_int64(stmt, 1);
        f.path = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2));
        f.fileOrder = sqlite3_column_int64(stmt, 3);
        f.durationSamples = sqlite3_column_int64(stmt, 4);
        f.startSample = sqlite3_column_int64(stmt, 5);
        f.endSample = sqlite3_column_int64(stmt, 6);
        f.fileSize = sqlite3_column_int64(stmt, 7);
        f.modifiedAt = sqlite3_column_int64(stmt, 8);
        files.push_back(f);
    }
    sqlite3_finalize(stmt);
    return files;
}
