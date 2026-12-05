#include "reader/audio/AudioLibraryDatabase.hpp"
#include <sqlite_modern_cpp.h>
#include <stdexcept>

class AudioLibraryDatabase::Impl {
  public:
    std::unique_ptr<sqlite::database> db;

    explicit Impl(const std::string& dbPath) {
        try {
            db = std::make_unique<sqlite::database>(dbPath);

            // Настройки для безопасной параллельной работы (WAL + ожидание при блокировке)
            *db << "PRAGMA busy_timeout = 5000;";
            *db << "PRAGMA foreign_keys = ON;";
            *db << "PRAGMA journal_mode = WAL;";
            *db << "PRAGMA synchronous = NORMAL;";

            createTables();
        } catch (const sqlite::sqlite_exception& e) {
            throw std::runtime_error(std::string("SQLite error in Impl init: ") + e.what() +
                                     " (code: " + std::to_string(e.get_code()) + ")");
        }
    }

    ~Impl() = default;

    void createTables() const {
        *db << "CREATE TABLE IF NOT EXISTS books ("
               "    id INTEGER PRIMARY KEY AUTOINCREMENT,"
               "    path TEXT NOT NULL UNIQUE,"
               "    total_duration_samples INTEGER NOT NULL DEFAULT 0,"
               "    file_count INTEGER NOT NULL DEFAULT 0,"
               "    updated_at INTEGER NOT NULL"
               ");";

        *db << "CREATE TABLE IF NOT EXISTS audio_files("
               "    id INTEGER PRIMARY KEY AUTOINCREMENT,"
               "    book_id INTEGER NOT NULL,"
               "    path TEXT NOT NULL,"
               "    file_order INTEGER NOT NULL,"
               "    duration_samples INTEGER NOT NULL,"
               "    start_sample INTEGER NOT NULL,"
               "    end_sample INTEGER NOT NULL,"
               "    file_size INTEGER NOT NULL,"
               "    modified_at INTEGER NOT NULL,"
               "    is_decoded INTEGER NOT NULL DEFAULT 0,"
               "    UNIQUE(book_id, file_order),"
               "    UNIQUE(book_id, path),"
               "    FOREIGN KEY(book_id) REFERENCES books(id)"
               "        ON DELETE CASCADE);";

        // Мягкая миграция, если БД уже была создана со старой схемой без is_decoded
        bool hasIsDecoded = false;
        *db << "PRAGMA table_info(audio_files);" >>
            [&](int /*cid*/, std::string name, std::string /*type*/, int /*notnull*/,
                std::optional<std::string> /*dflt*/, int /*pk*/) {
                if (name == "is_decoded") {
                    hasIsDecoded = true;
                }
            };

        if (!hasIsDecoded) {
            *db << "ALTER TABLE audio_files ADD COLUMN is_decoded INTEGER NOT NULL DEFAULT 0;";
        }

        *db << "CREATE INDEX IF NOT EXISTS idx_audio_files_timeline"
               "    ON audio_files("
               "        book_id, start_sample, end_sample);";
    }
};

AudioLibraryDatabase::AudioLibraryDatabase(const std::string& dbPath)
    : pImpl(std::make_unique<Impl>(dbPath)) {}

AudioLibraryDatabase::~AudioLibraryDatabase() = default;

void AudioLibraryDatabase::beginTransaction() {
    try {
        *pImpl->db << "BEGIN IMMEDIATE TRANSACTION;";
    } catch (const sqlite::sqlite_exception& e) {
        throw std::runtime_error(std::string("Failed to begin transaction: ") + e.what());
    }
}

void AudioLibraryDatabase::commitTransaction() {
    try {
        *pImpl->db << "COMMIT;";
    } catch (const sqlite::sqlite_exception& e) {
        throw std::runtime_error(std::string("Failed to commit transaction: ") + e.what());
    }
}

void AudioLibraryDatabase::rollbackTransaction() {
    try {
        *pImpl->db << "ROLLBACK;";
    } catch (const sqlite::sqlite_exception& e) {
        throw std::runtime_error(std::string("Failed to rollback transaction: ") + e.what());
    }
}

std::optional<BookRecord> AudioLibraryDatabase::findBook(const std::string& path) {
    std::optional<BookRecord> result;
    try {
        *pImpl->db << "SELECT id, path, total_duration_samples, file_count, updated_at FROM "
                      "books WHERE path = ?;"
                   << path >>
            [&](int64_t id, std::string rPath, int64_t totalDuration, int64_t fileCount,
                int64_t updatedAt) {
                result = BookRecord{id, std::move(rPath), totalDuration, fileCount, updatedAt};
            };
    } catch (const sqlite::sqlite_exception& e) {
        throw std::runtime_error(std::string("Failed to findBook: ") + e.what());
    }
    return result;
}

int64_t AudioLibraryDatabase::insertBook(const std::string& path, int64_t totalDuration,
                                         int64_t fileCount, int64_t updatedAt) {
    try {
        *pImpl->db << "INSERT INTO books(path, total_duration_samples, file_count, updated_at) "
                      "VALUES(?, ?, ?, ?);"
                   << path << totalDuration << fileCount << updatedAt;

        return pImpl->db->last_insert_rowid();
    } catch (const sqlite::sqlite_exception& e) {
        throw std::runtime_error(std::string("Failed to insertBook: ") + e.what());
    }
}

void AudioLibraryDatabase::updateBook(int64_t bookId, int64_t totalDuration, int64_t fileCount,
                                      int64_t updatedAt) {
    try {
        *pImpl->db << "UPDATE books SET total_duration_samples = ?, file_count = ?, updated_at = "
                      "? WHERE id = ?;"
                   << totalDuration << fileCount << updatedAt << bookId;
    } catch (const sqlite::sqlite_exception& e) {
        throw std::runtime_error(std::string("Failed to updateBook: ") + e.what());
    }
}

std::vector<AudioFileRecord> AudioLibraryDatabase::getFilesForBook(int64_t bookId) {
    std::vector<AudioFileRecord> files;
    try {
        *pImpl->db << "SELECT id, book_id, path, file_order, duration_samples, start_sample, "
                      "end_sample, file_size, modified_at, is_decoded "
                      "FROM audio_files WHERE book_id = ? ORDER BY file_order;"
                   << bookId >>
            [&](int64_t id, int64_t bId, std::string path, int64_t fileOrder, int64_t duration,
                int64_t start, int64_t end, int64_t size, int64_t modified, int isDecoded) {
                files.push_back(AudioFileRecord{
                    id,
                    bId,
                    std::move(path),
                    fileOrder,
                    duration,
                    start,
                    end,
                    size,
                    modified,
                    isDecoded != 0,
                });
            };
    } catch (const sqlite::sqlite_exception& e) {
        throw std::runtime_error(std::string("Failed to getFilesForBook: ") + e.what());
    }
    return files;
}

int64_t AudioLibraryDatabase::insertFile(const AudioFileRecord& file) {
    try {
        *pImpl->db << "INSERT INTO audio_files(book_id, path, file_order, duration_samples, "
                      "start_sample, end_sample, file_size, modified_at, is_decoded) "
                      "VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?);"
                   << file.bookId << file.path << file.fileOrder << file.durationSamples
                   << file.startSample << file.endSample << file.fileSize << file.modifiedAt
                   << (file.isDecoded ? 1 : 0);

        return pImpl->db->last_insert_rowid();
    } catch (const sqlite::sqlite_exception& e) {
        throw std::runtime_error(std::string("Failed to insertFile: ") + e.what());
    }
}

void AudioLibraryDatabase::updateFile(const AudioFileRecord& file) {
    try {
        *pImpl->db
            << "UPDATE audio_files SET file_order = ?, duration_samples = ?, start_sample = ?, "
               "end_sample = ?, file_size = ?, modified_at = ?, is_decoded = ? WHERE id = ?;"
            << file.fileOrder << file.durationSamples << file.startSample << file.endSample
            << file.fileSize << file.modifiedAt << (file.isDecoded ? 1 : 0) << file.id;
    } catch (const sqlite::sqlite_exception& e) {
        throw std::runtime_error(std::string("Failed to updateFile: ") + e.what());
    }
}

void AudioLibraryDatabase::deleteFile(int64_t fileId) {
    try {
        *pImpl->db << "DELETE FROM audio_files WHERE id = ?;" << fileId;
    } catch (const sqlite::sqlite_exception& e) {
        throw std::runtime_error(std::string("Failed to deleteFile: ") + e.what());
    }
}

std::vector<AudioFileRecord> AudioLibraryDatabase::findFilesIntersecting(int64_t bookId,
                                                                         int64_t startSample,
                                                                         int64_t endSample) {
    if (startSample >= endSample) {
        return {};
    }
    std::vector<AudioFileRecord> files;
    try {
        *pImpl->db << "SELECT id, book_id, path, file_order, duration_samples, start_sample, "
                      "end_sample, file_size, modified_at, is_decoded "
                      "FROM audio_files WHERE book_id = ? AND end_sample > ? AND start_sample < ? "
                      "ORDER BY file_order;"
                   << bookId << startSample << endSample >>
            [&](int64_t id, int64_t bId, std::string path, int64_t fileOrder, int64_t duration,
                int64_t start, int64_t end, int64_t size, int64_t modified, int isDecoded) {
                files.push_back(AudioFileRecord{
                    id,
                    bId,
                    std::move(path),
                    fileOrder,
                    duration,
                    start,
                    end,
                    size,
                    modified,
                    isDecoded != 0,
                });
            };
    } catch (const sqlite::sqlite_exception& e) {
        throw std::runtime_error(std::string("Failed to findFilesIntersecting: ") + e.what());
    }
    return files;
}
