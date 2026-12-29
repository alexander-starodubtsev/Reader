#include "Audio/fixtures/AudioTestFixture.hpp"
#include "reader/Audio/AudioFilesBase.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <stdexcept>

class AudioFilesBaseRefreshTests : public AudioTestFixture {
  protected:
    // Bump mtime by a full day. toUnixSeconds() truncates to whole seconds,
    // so any change below the one-second boundary would be invisible to
    // the staleness check. A day is unambiguously beyond that boundary.
    static void bumpMtime(const std::filesystem::path& path) {
        const auto t = std::filesystem::last_write_time(path);
        std::filesystem::last_write_time(path, t + std::chrono::hours(24));
    }
};

// -------- refresh() return value --------

TEST_F(AudioFilesBaseRefreshTests, RefreshOnUnchangedBookReturnsFalse) {
    createAudio("chapter.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();
    EXPECT_FALSE(af.refresh());
}

TEST_F(AudioFilesBaseRefreshTests, RefreshDetectsAddedFile) {
    createAudio("chapter.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();
    ASSERT_EQ(af.fileCount(), 1);

    createAudio("chapter2.wav", 1.0);
    EXPECT_TRUE(af.refresh());
    EXPECT_EQ(af.fileCount(), 2);
}

TEST_F(AudioFilesBaseRefreshTests, RefreshDetectsRemovedFile) {
    createAudio("a.wav", 1.0);
    createAudio("b.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();
    ASSERT_EQ(af.fileCount(), 2);

    std::filesystem::remove(tempDir / "a.wav");
    EXPECT_TRUE(af.refresh());
    EXPECT_EQ(af.fileCount(), 1);
    EXPECT_EQ(af.getFile(0).relPath, "b.wav");
}

TEST_F(AudioFilesBaseRefreshTests, RefreshDetectsReplacedFile) {
    createAudio("chapter.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();
    const auto sizeBefore = af.getFile(0).size;
    const double durationBefore = af.getFile(0).duration;

    // Replace with a longer file under the same name; size and duration
    // must both change in the database after refresh.
    std::filesystem::remove(tempDir / "chapter.wav");
    createAudio("chapter.wav", 2.0);

    EXPECT_TRUE(af.refresh());
    EXPECT_GT(af.getFile(0).size, sizeBefore);
    EXPECT_GT(af.getFile(0).duration, durationBefore);
    EXPECT_NEAR(af.getFile(0).duration, 2.0, 0.05);
}

TEST_F(AudioFilesBaseRefreshTests, RefreshDetectsMtimeOnlyChange) {
    createAudio("chapter.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();
    const auto mtimeBefore = af.getFile(0).mtime;

    bumpMtime(tempDir / "chapter.wav");
    EXPECT_TRUE(af.refresh());
    EXPECT_GT(af.getFile(0).mtime, mtimeBefore);
}

TEST_F(AudioFilesBaseRefreshTests, RefreshReassignsIndicesAfterRemoval) {
    createAudio("a.wav", 0.5);
    createAudio("b.wav", 0.5);
    createAudio("c.wav", 0.5);
    AudioFilesBase af(tempDir.string());
    af.prepare();
    ASSERT_EQ(af.fileCount(), 3);

    std::filesystem::remove(tempDir / "b.wav");
    af.refresh();

    EXPECT_EQ(af.getFile(0).relPath, "a.wav");
    EXPECT_EQ(af.getFile(1).relPath, "c.wav");
    EXPECT_THROW(af.getFile(2), std::runtime_error);
}

TEST_F(AudioFilesBaseRefreshTests, IdIsStableAcrossRefresh) {
    // A file whose size and mtime are unchanged must not get a new row id.
    createAudio("chapter.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();
    const auto idBefore = af.getFile(0).id;

    af.refresh();
    EXPECT_EQ(af.getFile(0).id, idBefore);
}

TEST_F(AudioFilesBaseRefreshTests, RefreshWithoutPrepareThrows) {
    AudioFilesBase af(tempDir.string());
    EXPECT_THROW(af.refresh(), std::runtime_error);
}

// -------- isStale() --------

TEST_F(AudioFilesBaseRefreshTests, IsStaleBeforePrepareReturnsTrue) {
    AudioFilesBase af(tempDir.string());
    EXPECT_TRUE(af.isStale());
}

TEST_F(AudioFilesBaseRefreshTests, IsStaleFalseRightAfterPrepare) {
    createAudio("chapter.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();
    EXPECT_FALSE(af.isStale());
}

TEST_F(AudioFilesBaseRefreshTests, IsStaleDetectsAddedFile) {
    createAudio("chapter.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();
    ASSERT_FALSE(af.isStale());

    createAudio("chapter2.wav", 1.0);
    EXPECT_TRUE(af.isStale());

    af.refresh();
    EXPECT_FALSE(af.isStale());
}

TEST_F(AudioFilesBaseRefreshTests, IsStaleDetectsRemovedFile) {
    createAudio("chapter.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();
    ASSERT_FALSE(af.isStale());

    std::filesystem::remove(tempDir / "chapter.wav");
    EXPECT_TRUE(af.isStale());
}

TEST_F(AudioFilesBaseRefreshTests, IsStaleDetectsMtimeChange) {
    createAudio("chapter.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();
    ASSERT_FALSE(af.isStale());

    bumpMtime(tempDir / "chapter.wav");
    EXPECT_TRUE(af.isStale());
}

TEST_F(AudioFilesBaseRefreshTests, IsStaleDoesNotSyncDatabase) {
    // isStale() is const and must not have the side effect of refreshing.
    createAudio("chapter.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();
    createAudio("chapter2.wav", 1.0);

    EXPECT_TRUE(af.isStale());
    EXPECT_EQ(af.fileCount(), 1); // still one, not two
}
