#include "Common/BookStoreTestFixture.hpp"

#include "reader/Audio/AudioFilesBase.hpp"
#include "reader/Storage/BookStore.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <string>

// ===========================================================================
// BookStore
// ===========================================================================

class BookStoreTest : public BookStoreTestFixture {};

TEST_F(BookStoreTest, PrepareCreatesSchemaV3AndCacheDir) {
    BookStore store(tempDir.string());
    EXPECT_FALSE(store.isOpen());
    EXPECT_EQ(store.schemaVersion(), 0);

    store.prepare();
    EXPECT_TRUE(store.isOpen());
    EXPECT_EQ(store.schemaVersion(), BookStore::kCurrentSchemaVersion);
    EXPECT_TRUE(std::filesystem::is_directory(store.cacheDir()));
    EXPECT_EQ(std::filesystem::path(store.dbPath()).filename(), "meta.db");
    EXPECT_EQ(std::filesystem::path(store.cacheDir()).parent_path(),
              std::filesystem::path(store.bookDir()));

    EXPECT_NO_THROW(store.prepare());
    EXPECT_EQ(store.schemaVersion(), BookStore::kCurrentSchemaVersion);
}

TEST_F(BookStoreTest, PathNormalizationStripsTrailingSeparator) {
    BookStore store(tempDir.string() + "/./");
    store.prepare();
    std::string expected = std::filesystem::absolute(tempDir).lexically_normal().string();
    while (expected.size() > 1 && expected.back() == '/') {
        expected.pop_back();
    }
    EXPECT_EQ(store.bookDir(), expected);
}

TEST_F(BookStoreTest, PrepareThrowsOnMissingDirectory) {
    const auto missing = tempDir / "missing";
    BookStore store(missing.string());
    EXPECT_THROW(store.prepare(), std::runtime_error);
    EXPECT_FALSE(store.isOpen());
}

TEST_F(BookStoreTest, MigratesLegacyAudioSchemaPreservingData) {
    const auto cacheDir = tempDir / ".book_cache";
    std::filesystem::create_directories(cacheDir);
    const auto dbPath = cacheDir / "meta.db";

    {
        sqlite::sqlite_config config;
        config.flags = sqlite::OpenFlags::READWRITE | sqlite::OpenFlags::CREATE;
        sqlite::database db(dbPath.string(), config);
        db << "CREATE TABLE files ("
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
              ");";
        db << "CREATE INDEX files_idx ON files(idx);";
        db << "CREATE TABLE book_meta (key TEXT PRIMARY KEY, value TEXT NOT NULL);";
        db << "INSERT INTO files(rel_path, idx, duration, sample_rate, channels, codec, "
              "bitrate, size, mtime, title) VALUES('ch01.mp3', 0, 62.5, 44100, 1, 'mp3', "
              "128000, 1000, 1234, 'Chapter 1');";
        db << "INSERT INTO book_meta(key, value) VALUES('position:default', '12.5');";
        db << "PRAGMA user_version = 1;";
    }

    BookStore store(tempDir.string());
    store.prepare();
    EXPECT_EQ(store.schemaVersion(), BookStore::kCurrentSchemaVersion);

    auto& db = store.db();
    double duration = 0.0;
    std::string title;
    db << "SELECT duration, title FROM files WHERE rel_path = 'ch01.mp3';" >>
        [&](double storedDuration, std::string storedTitle) {
            duration = storedDuration;
            title = std::move(storedTitle);
        };
    EXPECT_DOUBLE_EQ(duration, 62.5);
    EXPECT_EQ(title, "Chapter 1");

    std::string position;
    db << "SELECT value FROM book_meta WHERE key = 'position:default';" >>
        [&](std::string value) { position = std::move(value); };
    EXPECT_EQ(position, "12.5");

    int tableCount = 0;
    db << "SELECT COUNT(*) FROM sqlite_master WHERE type = 'table' AND name IN "
          "('text_documents', 'text_nodes', 'tokens', 'transcripts', "
          "'transcript_segments', 'transcript_words', 'anchors', 'coverage', "
          "'processing_state');" >>
        tableCount;
    EXPECT_EQ(tableCount, 9);
}

TEST_F(BookStoreTest, AudioFilesBaseAndBookStoreShareDatabase) {
    {
        BookStore store(tempDir.string());
        store.prepare();
    }
    {
        AudioFilesBase files(tempDir.string());
        files.prepare();
        files.setBookMeta("custom", "value");
        files.savePosition("track", 7.5);
    }
    {
        BookStore store(tempDir.string());
        store.prepare();
        EXPECT_EQ(store.schemaVersion(), BookStore::kCurrentSchemaVersion);
        auto& db = store.db();
        std::string custom;
        db << "SELECT value FROM book_meta WHERE key = 'custom';" >>
            [&](std::string value) { custom = std::move(value); };
        EXPECT_EQ(custom, "value");
    }
}

TEST_F(BookStoreTest, RejectsNewerSchemaVersion) {
    const auto cacheDir = tempDir / ".book_cache";
    std::filesystem::create_directories(cacheDir);
    {
        sqlite::sqlite_config config;
        config.flags = sqlite::OpenFlags::READWRITE | sqlite::OpenFlags::CREATE;
        sqlite::database db((cacheDir / "meta.db").string(), config);
        db << "PRAGMA user_version = 99;";
    }
    BookStore store(tempDir.string());
    EXPECT_THROW(store.prepare(), std::runtime_error);
    EXPECT_FALSE(store.isOpen());
}
