#include "Audio/fixtures/AudioTestFixture.hpp"
#include "reader/Audio/AudioFilesBase.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

// Covers error paths in AudioFilesBase::prepare() and refreshLocked(),
// especially the SQLite transaction rollback when a file fails probing.

class AudioFilesBaseErrorHandlingTests : public AudioTestFixture {
  protected:
    void writeCorruptedWav(const std::string& name) {
        std::ofstream out(tempDir / name, std::ios::binary);
        ASSERT_TRUE(out.is_open());
        out << "this is not a wav file, just plain text";
    }
};

// -------- corrupted files --------

TEST_F(AudioFilesBaseErrorHandlingTests, PrepareThrowsOnCorruptedWav) {
    // A file with a valid audio extension but garbage content passes the
    // extension filter and fails at probe time. prepare() must surface the
    // error rather than silently indexing an unreadable file.
    writeCorruptedWav("broken.wav");

    AudioFilesBase af(tempDir.string());
    EXPECT_THROW(af.prepare(), std::runtime_error);
}

TEST_F(AudioFilesBaseErrorHandlingTests, RefreshThrowsOnCorruptedNewFile) {
    createAudio("valid.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();
    ASSERT_EQ(af.fileCount(), 1);

    writeCorruptedWav("broken.wav");
    EXPECT_THROW(af.refresh(), std::runtime_error);
}

TEST_F(AudioFilesBaseErrorHandlingTests, RefreshRollbackPreservesExistingState) {
    // refreshLocked() wraps its work in BEGIN IMMEDIATE / COMMIT with an
    // explicit ROLLBACK on exception. After a failed refresh the database
    // must contain exactly what it contained before the call: the valid
    // file with its original row id, no trace of the corrupted file.
    createAudio("valid.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();
    ASSERT_EQ(af.fileCount(), 1);
    const int64_t idBefore = af.getFile(0).id;
    const std::string pathBefore = af.getFile(0).relPath;

    writeCorruptedWav("broken.wav");
    EXPECT_THROW(af.refresh(), std::runtime_error);

    EXPECT_EQ(af.fileCount(), 1);
    EXPECT_EQ(af.getFile(0).id, idBefore);
    EXPECT_EQ(af.getFile(0).relPath, pathBefore);
}

TEST_F(AudioFilesBaseErrorHandlingTests, IsStaleRemainsTrueAfterFailedRefresh) {
    // A failed refresh does not clear the stale flag: the corrupted file is
    // still on disk and still missing from the database.
    createAudio("valid.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();
    writeCorruptedWav("broken.wav");

    EXPECT_TRUE(af.isStale());
    EXPECT_THROW(af.refresh(), std::runtime_error);
    EXPECT_TRUE(af.isStale());
}

TEST_F(AudioFilesBaseErrorHandlingTests, RefreshSucceedsAfterCorruptedFileRemoved) {
    createAudio("valid.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();
    writeCorruptedWav("broken.wav");
    EXPECT_THROW(af.refresh(), std::runtime_error);

    std::filesystem::remove(tempDir / "broken.wav");
    EXPECT_FALSE(af.refresh());
    EXPECT_EQ(af.fileCount(), 1);
}

// -------- cache dir is a regular file --------

TEST_F(AudioFilesBaseErrorHandlingTests, PrepareThrowsWhenCacheDirIsAFile) {
    // If .book_cache exists as a regular file (leftover from a bad manual
    // operation), the "if !exists" branch is skipped and SQLite fails to
    // open .book_cache/meta.db. The caller must see a runtime_error.
    std::ofstream out(tempDir / ".book_cache");
    ASSERT_TRUE(out.is_open());
    out << "i am not a directory";
    out.close();

    AudioFilesBase af(tempDir.string());
    EXPECT_THROW(af.prepare(), std::runtime_error);
}

// -------- book directory lifecycle --------

TEST_F(AudioFilesBaseErrorHandlingTests, IsStaleAfterAllFilesRemovedIsTrue) {
    createAudio("chapter.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();
    ASSERT_FALSE(af.isStale());

    std::filesystem::remove(tempDir / "chapter.wav");
    EXPECT_TRUE(af.isStale());

    EXPECT_TRUE(af.refresh());
    EXPECT_EQ(af.fileCount(), 0);
    EXPECT_FALSE(af.isStale());
}

TEST_F(AudioFilesBaseErrorHandlingTests, IsStaleOnUnpreparedInstanceIsTrue) {
    // isStale() short-circuits to true when no database is open yet.
    AudioFilesBase af(tempDir.string());
    EXPECT_TRUE(af.isStale());
}

TEST_F(AudioFilesBaseErrorHandlingTests, PrepareThrowsOnCorruptedDatabase) {
    // A file at .book_cache/meta.db that is not a valid SQLite database
    // must produce a runtime_error, not a crash or a silent empty book.
    // The cache directory has to exist before prepare() opens the DB, so
    // create it manually.
    std::filesystem::create_directories(tempDir / ".book_cache");
    std::ofstream out(tempDir / ".book_cache" / "meta.db", std::ios::binary);
    ASSERT_TRUE(out.is_open());
    out << "this is not an sqlite database";
    out.close();

    AudioFilesBase af(tempDir.string());
    EXPECT_THROW(af.prepare(), std::runtime_error);
}
