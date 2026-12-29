#include "reader/Storage/BookStore.hpp"

#include "reader/Logging/logging.hpp"

#include <exception>
#include <filesystem>
#include <stdexcept>
#include <string>

namespace fs = std::filesystem;

namespace {

std::string normalizeBookDir(const std::string& bookDir) {
    if (bookDir.empty()) {
        throw std::runtime_error("BookStore: empty bookDir");
    }
    std::error_code errorCode;
    fs::path absolute = fs::absolute(bookDir, errorCode);
    if (errorCode) {
        throw std::runtime_error("BookStore: cannot resolve '" + bookDir +
                                 "': " + errorCode.message());
    }
    std::string normalized = absolute.lexically_normal().string();
    while (normalized.size() > 1 && (normalized.back() == '/' || normalized.back() == '\\')) {
        normalized.pop_back();
    }
    return normalized;
}

void executeAll(sqlite::database& db, std::initializer_list<const char*> statements) {
    for (const char* sql : statements) {
        try {
            db << sql;
        } catch (const std::exception& e) {
            throw std::runtime_error(std::string("SQL failed: ") + sql + " -> " + e.what());
        }
    }
}

void migrateToV1(sqlite::database& db) {
    executeAll(db, {
                       "CREATE TABLE IF NOT EXISTS files ("
                       "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
                       "  rel_path TEXT NOT NULL UNIQUE,"
                       "  idx INTEGER NOT NULL,"
                       "  duration REAL NOT NULL,"
                       "  sample_rate INTEGER NOT NULL,"
                       "  channels INTEGER NOT NULL,"
                       "  codec TEXT NOT NULL,"
                       "  bitrate INTEGER NOT NULL,"
                       "  size INTEGER NOT NULL,"
                       "  mtime INTEGER NOT NULL,"
                       "  title TEXT NOT NULL DEFAULT ''"
                       ");",
                       "CREATE INDEX IF NOT EXISTS files_idx ON files(idx);",
                       "CREATE TABLE IF NOT EXISTS book_meta ("
                       "  key TEXT PRIMARY KEY,"
                       "  value TEXT NOT NULL"
                       ");",
                   });
}

void migrateToV2(sqlite::database& db) {
    executeAll(db,
               {
                   "CREATE TABLE IF NOT EXISTS text_documents ("
                   "  id INTEGER PRIMARY KEY CHECK (id = 1),"
                   "  source_path TEXT NOT NULL DEFAULT '',"
                   "  source_format TEXT NOT NULL DEFAULT '',"
                   "  content_hash TEXT NOT NULL,"
                   "  import_version INTEGER NOT NULL,"
                   "  normalization_version INTEGER NOT NULL,"
                   "  tokenizer_version INTEGER NOT NULL,"
                   "  display_text TEXT NOT NULL,"
                   "  node_count INTEGER NOT NULL,"
                   "  token_count INTEGER NOT NULL,"
                   "  created_at INTEGER NOT NULL,"
                   "  updated_at INTEGER NOT NULL"
                   ");",
                   "CREATE TABLE IF NOT EXISTS text_nodes ("
                   "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
                   "  document_id INTEGER NOT NULL REFERENCES text_documents(id) ON DELETE CASCADE,"
                   "  parent_id INTEGER NOT NULL DEFAULT 0,"
                   "  order_index INTEGER NOT NULL,"
                   "  kind INTEGER NOT NULL,"
                   "  depth INTEGER NOT NULL DEFAULT 0,"
                   "  display_text TEXT NOT NULL,"
                   "  normalized_text TEXT NOT NULL,"
                   "  display_start INTEGER NOT NULL,"
                   "  display_end INTEGER NOT NULL"
                   ");",
                   "CREATE INDEX IF NOT EXISTS idx_text_nodes_doc_order"
                   "  ON text_nodes(document_id, order_index);",
                   "CREATE INDEX IF NOT EXISTS idx_text_nodes_parent ON text_nodes(parent_id);",
                   "CREATE TABLE IF NOT EXISTS tokens ("
                   "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
                   "  node_id INTEGER NOT NULL REFERENCES text_nodes(id) ON DELETE CASCADE,"
                   "  token_index INTEGER NOT NULL,"
                   "  global_index INTEGER NOT NULL UNIQUE,"
                   "  text TEXT NOT NULL,"
                   "  display_start INTEGER NOT NULL,"
                   "  display_end INTEGER NOT NULL,"
                   "  normalized_start INTEGER NOT NULL DEFAULT 0,"
                   "  normalized_end INTEGER NOT NULL DEFAULT 0"
                   ");",
                   "CREATE INDEX IF NOT EXISTS idx_tokens_node ON tokens(node_id, token_index);",
                   "CREATE INDEX IF NOT EXISTS idx_tokens_global ON tokens(global_index);",
                   "CREATE INDEX IF NOT EXISTS idx_tokens_text ON tokens(text);",
                   "CREATE VIRTUAL TABLE IF NOT EXISTS search_fts USING fts5("
                   "  normalized_text,"
                   "  tokenize='unicode61 remove_diacritics 2'"
                   ");",
               });
}

void migrateToV3(sqlite::database& db) {
    executeAll(
        db,
        {
            "CREATE TABLE IF NOT EXISTS transcripts ("
            "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
            "  cache_key TEXT NOT NULL UNIQUE,"
            "  content_hash TEXT NOT NULL,"
            "  model TEXT NOT NULL,"
            "  language TEXT NOT NULL,"
            "  options_hash TEXT NOT NULL,"
            "  chunk_start_seconds REAL NOT NULL,"
            "  chunk_end_seconds REAL NOT NULL,"
            "  no_speech INTEGER NOT NULL DEFAULT 0,"
            "  full_text TEXT NOT NULL DEFAULT '',"
            "  created_at INTEGER NOT NULL"
            ");",
            "CREATE TABLE IF NOT EXISTS transcript_segments ("
            "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
            "  transcript_id INTEGER NOT NULL REFERENCES transcripts(id) ON DELETE CASCADE,"
            "  segment_index INTEGER NOT NULL,"
            "  start_seconds REAL NOT NULL,"
            "  end_seconds REAL NOT NULL,"
            "  text TEXT NOT NULL"
            ");",
            "CREATE INDEX IF NOT EXISTS idx_transcript_segments_transcript"
            "  ON transcript_segments(transcript_id, segment_index);",
            "CREATE TABLE IF NOT EXISTS transcript_words ("
            "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
            "  segment_id INTEGER NOT NULL REFERENCES transcript_segments(id) ON DELETE CASCADE,"
            "  word_index INTEGER NOT NULL,"
            "  start_seconds REAL NOT NULL,"
            "  end_seconds REAL NOT NULL,"
            "  text TEXT NOT NULL,"
            "  confidence REAL NOT NULL DEFAULT 0"
            ");",
            "CREATE INDEX IF NOT EXISTS idx_transcript_words_segment"
            "  ON transcript_words(segment_id, word_index);",
            "CREATE TABLE IF NOT EXISTS anchors ("
            "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
            "  audio_seconds REAL NOT NULL,"
            "  node_id INTEGER NOT NULL,"
            "  token_index INTEGER NOT NULL,"
            "  global_token_index INTEGER NOT NULL,"
            "  char_offset INTEGER NOT NULL,"
            "  confidence REAL NOT NULL,"
            "  status TEXT NOT NULL CHECK(status IN ('tentative','confirmed','rejected')),"
            "  algorithm_version INTEGER NOT NULL DEFAULT 1,"
            "  model_version TEXT NOT NULL DEFAULT '',"
            "  created_at INTEGER NOT NULL,"
            "  updated_at INTEGER NOT NULL"
            ");",
            "CREATE INDEX IF NOT EXISTS idx_anchors_audio ON anchors(audio_seconds);",
            "CREATE INDEX IF NOT EXISTS idx_anchors_text"
            "  ON anchors(global_token_index, char_offset);",
            "CREATE TABLE IF NOT EXISTS coverage ("
            "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
            "  range_start REAL NOT NULL,"
            "  range_end REAL NOT NULL,"
            "  status TEXT NOT NULL CHECK(status IN ('processed','failed','unresolved')),"
            "  algorithm_version INTEGER NOT NULL DEFAULT 1,"
            "  model_version TEXT NOT NULL DEFAULT '',"
            "  retry_count INTEGER NOT NULL DEFAULT 0,"
            "  error TEXT NOT NULL DEFAULT '',"
            "  updated_at INTEGER NOT NULL,"
            "  UNIQUE(range_start, range_end)"
            ");",
            "CREATE INDEX IF NOT EXISTS idx_coverage_range ON coverage(range_start, range_end);",
            "CREATE TABLE IF NOT EXISTS processing_state ("
            "  key TEXT PRIMARY KEY,"
            "  value TEXT NOT NULL"
            ");",
        });
}

} // namespace

void migrateBookStoreSchema(sqlite::database& db) {
    auto logger = Logging::Get();

    int version = 0;
    db << "PRAGMA user_version;" >> version;

    if (version > BookStore::kCurrentSchemaVersion) {
        throw std::runtime_error("BookStore: database schema version " + std::to_string(version) +
                                 " is newer than supported version " +
                                 std::to_string(BookStore::kCurrentSchemaVersion));
    }

    if (version == BookStore::kCurrentSchemaVersion) {
        return;
    }

    try {
        db << "BEGIN IMMEDIATE;";
        while (version < BookStore::kCurrentSchemaVersion) {
            const int next = version + 1;
            logger->info("Migrating book database schema: {} -> {}", version, next);
            switch (next) {
            case 1:
                migrateToV1(db);
                break;
            case 2:
                migrateToV2(db);
                break;
            case 3:
                migrateToV3(db);
                break;
            default:
                throw std::runtime_error("BookStore: unknown migration " + std::to_string(next));
            }
            // PRAGMA does not accept bound parameters in all builds.
            db << "PRAGMA user_version = " + std::to_string(next) + ";";
            version = next;
        }
        db << "COMMIT;";
    } catch (const std::exception& e) {
        logger->error("Book database schema migration failed: {}", e.what());
        try {
            db << "ROLLBACK;";
        } catch (...) { // NOLINT(bugprone-empty-catch)
        }
        throw std::runtime_error(std::string("BookStore: schema migration failed: ") + e.what());
    }
}

struct BookStore::Impl {
    std::string bookDir;
    std::string cacheDir;
    std::string dbPath;
    std::unique_ptr<sqlite::database> db;
    mutable std::recursive_mutex mtx;
};

BookStore::BookStore(const std::string& bookDir) : impl_(std::make_unique<Impl>()) {
    impl_->bookDir = normalizeBookDir(bookDir);
    impl_->cacheDir = (fs::path(impl_->bookDir) / ".book_cache").string();
    impl_->dbPath = (fs::path(impl_->cacheDir) / "meta.db").string();
}

BookStore::~BookStore() = default;
BookStore::BookStore(BookStore&&) noexcept = default;
BookStore& BookStore::operator=(BookStore&&) noexcept = default;

void BookStore::prepare() {
    auto logger = Logging::Get();
    std::lock_guard<std::recursive_mutex> guard(impl_->mtx);

    if (impl_->db) {
        migrateBookStoreSchema(*impl_->db);
        return;
    }

    std::error_code errorCode;
    if (!fs::exists(impl_->bookDir, errorCode) || !fs::is_directory(impl_->bookDir, errorCode)) {
        throw std::runtime_error("BookStore: book directory does not exist: " + impl_->bookDir);
    }
    if (!fs::exists(impl_->cacheDir, errorCode)) {
        errorCode.clear();
        fs::create_directories(impl_->cacheDir, errorCode);
        if (errorCode) {
            throw std::runtime_error("BookStore: cannot create cache dir '" + impl_->cacheDir +
                                     "': " + errorCode.message());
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

        migrateBookStoreSchema(*connection);

        impl_->db = std::move(connection);
        logger->info("Book store ready: path='{}', schema_version={}", impl_->dbPath,
                     schemaVersion());
    } catch (const std::exception& e) {
        logger->error("Failed to open book store: path='{}', error='{}'", impl_->dbPath, e.what());
        if (std::string(e.what()).find("schema migration failed") != std::string::npos) {
            throw;
        }
        throw std::runtime_error("BookStore: failed to open/init database '" + impl_->dbPath +
                                 "': " + e.what());
    }
}

bool BookStore::isOpen() const { return impl_->db != nullptr; }

const std::string& BookStore::bookDir() const { return impl_->bookDir; }
const std::string& BookStore::cacheDir() const { return impl_->cacheDir; }
const std::string& BookStore::dbPath() const { return impl_->dbPath; }

int BookStore::schemaVersion() const {
    std::lock_guard<std::recursive_mutex> guard(impl_->mtx);
    if (!impl_->db) {
        return 0;
    }
    int version = 0;
    *impl_->db << "PRAGMA user_version;" >> version;
    return version;
}

BookStore::Lock BookStore::lock() const { return Lock(impl_->mtx); }

sqlite::database& BookStore::db() {
    std::lock_guard<std::recursive_mutex> guard(impl_->mtx);
    if (!impl_->db) {
        throw std::runtime_error("BookStore: prepare() not called");
    }
    return *impl_->db;
}

const sqlite::database& BookStore::db() const {
    std::lock_guard<std::recursive_mutex> guard(impl_->mtx);
    if (!impl_->db) {
        throw std::runtime_error("BookStore: prepare() not called");
    }
    return *impl_->db;
}

void BookStore::beginWrite() {
    auto& connection = db();
    connection << "BEGIN IMMEDIATE;";
}

void BookStore::commit() {
    auto& connection = db();
    connection << "COMMIT;";
}

void BookStore::rollback() noexcept {
    try {
        auto& connection = db();
        connection << "ROLLBACK;";
    } catch (...) { // NOLINT(bugprone-empty-catch)
    }
}
