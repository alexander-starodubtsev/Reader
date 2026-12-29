#include "reader/App/LibraryService.hpp"

#include "reader/Logging/logging.hpp"

#include <sqlite_modern_cpp.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>

namespace fs = std::filesystem;

namespace {

constexpr int kLibrarySchemaVersion = 1;

int64_t nowUnixSeconds() {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::string normalizeDir(const std::string& bookDir) {
    if (bookDir.empty()) {
        throw std::runtime_error("LibraryService: empty book directory");
    }
    std::error_code ec;
    fs::path absolute = fs::absolute(bookDir, ec);
    if (ec) {
        throw std::runtime_error("LibraryService: cannot resolve '" + bookDir +
                                 "': " + ec.message());
    }
    fs::path canonical = fs::weakly_canonical(absolute, ec);
    if (!ec) {
        absolute = canonical;
    }
    std::string normalized = absolute.lexically_normal().string();
    while (normalized.size() > 1 && (normalized.back() == '/' || normalized.back() == '\\')) {
        normalized.pop_back();
    }
    return normalized;
}

std::string inferFormat(const std::string& path) {
    std::string ext = fs::path(path).extension().string();
    if (!ext.empty() && ext.front() == '.') {
        ext.erase(ext.begin());
    }
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext;
}

std::string defaultTitle(const std::string& dir) {
    const std::string name = fs::path(dir).filename().string();
    return name.empty() ? dir : name;
}

LibraryBook readBook(int64_t id, std::string bookDir, std::string title, std::string author,
                     std::string textPath, std::string textFormat, int64_t addedAt,
                     int64_t lastOpenedAt) {
    LibraryBook book;
    book.id = id;
    book.bookDir = std::move(bookDir);
    book.title = std::move(title);
    book.author = std::move(author);
    book.textPath = std::move(textPath);
    book.textFormat = std::move(textFormat);
    book.addedAt = addedAt;
    book.lastOpenedAt = lastOpenedAt;
    return book;
}

const char* kBookColumns = "id, book_dir, title, author, text_path, text_format, added_at, "
                           "last_opened_at";

} // namespace

struct LibraryService::Impl {
    std::string dbPath;
    std::unique_ptr<sqlite::database> db;
    mutable std::recursive_mutex mutex;

    void requireOpen() const {
        if (!db) {
            throw std::runtime_error("LibraryService: prepare() not called");
        }
    }

    static void migrate(sqlite::database& connection) {
        int version = 0;
        connection << "PRAGMA user_version;" >> version;
        if (version > kLibrarySchemaVersion) {
            throw std::runtime_error("LibraryService: database schema version " +
                                     std::to_string(version) + " is newer than supported version " +
                                     std::to_string(kLibrarySchemaVersion));
        }
        if (version == kLibrarySchemaVersion) {
            return;
        }

        connection << "BEGIN IMMEDIATE;";
        try {
            if (version < 1) {
                connection << "CREATE TABLE IF NOT EXISTS library_meta ("
                              "  key TEXT PRIMARY KEY,"
                              "  value TEXT NOT NULL"
                              ");";
                connection << "CREATE TABLE IF NOT EXISTS books ("
                              "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
                              "  book_dir TEXT NOT NULL UNIQUE,"
                              "  title TEXT NOT NULL DEFAULT '',"
                              "  author TEXT NOT NULL DEFAULT '',"
                              "  text_path TEXT NOT NULL DEFAULT '',"
                              "  text_format TEXT NOT NULL DEFAULT '',"
                              "  added_at INTEGER NOT NULL,"
                              "  last_opened_at INTEGER NOT NULL DEFAULT 0"
                              ");";
                connection << "CREATE INDEX IF NOT EXISTS idx_books_last_opened"
                              " ON books(last_opened_at DESC, added_at DESC);";
            }
            connection << "PRAGMA user_version = " + std::to_string(kLibrarySchemaVersion) + ";";
            connection << "COMMIT;";
        } catch (...) {
            try {
                connection << "ROLLBACK;";
            } catch (...) { // NOLINT(bugprone-empty-catch)
            }
            throw;
        }
    }
};

LibraryService::LibraryService(const std::string& dbPath) : impl_(std::make_unique<Impl>()) {
    if (dbPath.empty()) {
        throw std::runtime_error("LibraryService: empty database path");
    }
    std::error_code ec;
    fs::path absolute = fs::absolute(fs::path(dbPath), ec);
    if (ec) {
        throw std::runtime_error("LibraryService: cannot resolve database path '" + dbPath +
                                 "': " + ec.message());
    }
    impl_->dbPath = absolute.lexically_normal().string();
}

LibraryService::~LibraryService() = default;

void LibraryService::prepare() {
    auto logger = Logging::Get();
    std::lock_guard<std::recursive_mutex> lock(impl_->mutex);
    if (impl_->db) {
        Impl::migrate(*impl_->db);
        return;
    }

    const fs::path dbFile(impl_->dbPath);
    std::error_code ec;
    if (dbFile.has_parent_path()) {
        fs::create_directories(dbFile.parent_path(), ec);
        if (ec) {
            throw std::runtime_error("LibraryService: cannot create directory '" +
                                     dbFile.parent_path().string() + "': " + ec.message());
        }
    }

    try {
        sqlite::sqlite_config config;
        config.flags = sqlite::OpenFlags::READWRITE | sqlite::OpenFlags::CREATE;
        auto connection = std::make_unique<sqlite::database>(impl_->dbPath, config);
        {
            std::string mode;
            *connection << "PRAGMA journal_mode=WAL;" >> mode;
        }
        *connection << "PRAGMA synchronous=NORMAL;";
        *connection << "PRAGMA foreign_keys=ON;";
        *connection << "PRAGMA busy_timeout=5000;";
        Impl::migrate(*connection);
        impl_->db = std::move(connection);
        logger->info("Library registry ready: path='{}'", impl_->dbPath);
    } catch (const std::exception& e) {
        logger->error("Failed to open library registry '{}': {}", impl_->dbPath, e.what());
        throw std::runtime_error("LibraryService: failed to open/init database '" + impl_->dbPath +
                                 "': " + e.what());
    }
}

LibraryBook LibraryService::addBook(const std::string& bookDir, const std::string& title,
                                    const std::string& author) {
    auto logger = Logging::Get();
    std::lock_guard<std::recursive_mutex> lock(impl_->mutex);
    impl_->requireOpen();

    const std::string dir = normalizeDir(bookDir);
    std::error_code ec;
    if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) {
        throw std::runtime_error("LibraryService: book directory does not exist: " + dir);
    }

    auto existing = findByDir(dir);
    const int64_t now = nowUnixSeconds();
    if (existing.has_value()) {
        LibraryBook updated = *existing;
        if (!title.empty()) {
            updated.title = title;
        }
        if (!author.empty()) {
            updated.author = author;
        }
        *impl_->db << "UPDATE books SET title=?, author=? WHERE id=?;" << updated.title
                   << updated.author << updated.id;
        logger->debug("Library book updated: id={}, dir='{}'", updated.id, updated.bookDir);
        return updated;
    }

    const std::string resolvedTitle = title.empty() ? defaultTitle(dir) : title;
    auto& db = *impl_->db;
    db << "INSERT INTO books(book_dir, title, author, added_at, last_opened_at) "
          "VALUES(?, ?, ?, ?, 0);"
       << dir << resolvedTitle << author << now;
    const int64_t id = static_cast<int64_t>(db.last_insert_rowid());

    LibraryBook book;
    book.id = id;
    book.bookDir = dir;
    book.title = resolvedTitle;
    book.author = author;
    book.addedAt = now;
    logger->info("Library book added: id={}, title='{}', dir='{}'", book.id, book.title,
                 book.bookDir);
    return book;
}

std::optional<LibraryBook> LibraryService::book(int64_t id) const {
    std::lock_guard<std::recursive_mutex> lock(impl_->mutex);
    impl_->requireOpen();
    std::optional<LibraryBook> result;
    *impl_->db << (std::string("SELECT ") + kBookColumns + " FROM books WHERE id = ?;") << id >>
        [&](int64_t rowId, std::string bookDir, std::string title, std::string author,
            std::string textPath, std::string textFormat, int64_t addedAt, int64_t lastOpenedAt) {
            result = readBook(rowId, std::move(bookDir), std::move(title), std::move(author),
                              std::move(textPath), std::move(textFormat), addedAt, lastOpenedAt);
        };
    return result;
}

std::optional<LibraryBook> LibraryService::findByDir(const std::string& bookDir) const {
    std::lock_guard<std::recursive_mutex> lock(impl_->mutex);
    impl_->requireOpen();
    const std::string dir = normalizeDir(bookDir);
    std::optional<LibraryBook> result;
    *impl_->db << (std::string("SELECT ") + kBookColumns + " FROM books WHERE book_dir = ?;")
               << dir >>
        [&](int64_t rowId, std::string storedDir, std::string title, std::string author,
            std::string textPath, std::string textFormat, int64_t addedAt, int64_t lastOpenedAt) {
            result = readBook(rowId, std::move(storedDir), std::move(title), std::move(author),
                              std::move(textPath), std::move(textFormat), addedAt, lastOpenedAt);
        };
    return result;
}

std::vector<LibraryBook> LibraryService::listBooks() const {
    std::lock_guard<std::recursive_mutex> lock(impl_->mutex);
    impl_->requireOpen();
    std::vector<LibraryBook> books;
    *impl_->db << (std::string("SELECT ") + kBookColumns +
                   " FROM books ORDER BY last_opened_at DESC, added_at DESC, id DESC;") >>
        [&](int64_t rowId, std::string bookDir, std::string title, std::string author,
            std::string textPath, std::string textFormat, int64_t addedAt, int64_t lastOpenedAt) {
            books.push_back(readBook(rowId, std::move(bookDir), std::move(title), std::move(author),
                                     std::move(textPath), std::move(textFormat), addedAt,
                                     lastOpenedAt));
        };
    return books;
}

bool LibraryService::updateMetadata(int64_t id, const std::string& title,
                                    const std::string& author) {
    auto bookValue = book(id);
    if (!bookValue.has_value()) {
        return false;
    }
    const std::string newTitle = title.empty() ? bookValue->title : title;
    const std::string newAuthor = author.empty() ? bookValue->author : author;
    std::lock_guard<std::recursive_mutex> lock(impl_->mutex);
    impl_->requireOpen();
    *impl_->db << "UPDATE books SET title=?, author=? WHERE id=?;" << newTitle << newAuthor << id;
    return true;
}

bool LibraryService::setTextSource(int64_t id, const std::string& textPath,
                                   const std::string& format) {
    auto bookValue = book(id);
    if (!bookValue.has_value()) {
        return false;
    }
    if (textPath.empty()) {
        return false;
    }

    fs::path filePath(textPath);
    if (filePath.is_relative()) {
        filePath = fs::path(bookValue->bookDir) / filePath;
    }
    std::error_code ec;
    fs::path absolute = fs::absolute(filePath, ec);
    if (!ec) {
        filePath = absolute;
    }
    filePath = filePath.lexically_normal();

    const std::string resolved = filePath.string();
    const std::string resolvedFormat = format.empty() ? inferFormat(resolved) : format;

    std::lock_guard<std::recursive_mutex> lock(impl_->mutex);
    impl_->requireOpen();
    *impl_->db << "UPDATE books SET text_path=?, text_format=? WHERE id=?;" << resolved
               << resolvedFormat << id;
    return true;
}

int64_t LibraryService::touchOpened(int64_t id) {
    const int64_t now = nowUnixSeconds();
    std::lock_guard<std::recursive_mutex> lock(impl_->mutex);
    impl_->requireOpen();
    *impl_->db << "UPDATE books SET last_opened_at=? WHERE id=?;" << now << id;
    return now;
}

bool LibraryService::removeBook(int64_t id) {
    if (!book(id).has_value()) {
        return false;
    }
    std::lock_guard<std::recursive_mutex> lock(impl_->mutex);
    impl_->requireOpen();
    *impl_->db << "DELETE FROM books WHERE id=?;" << id;
    return true;
}

int LibraryService::schemaVersion() const {
    std::lock_guard<std::recursive_mutex> lock(impl_->mutex);
    impl_->requireOpen();
    int version = 0;
    *impl_->db << "PRAGMA user_version;" >> version;
    return version;
}
