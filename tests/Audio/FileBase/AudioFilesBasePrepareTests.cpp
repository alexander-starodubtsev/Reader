#include "Audio/fixtures/AudioTestFixture.hpp"
#include "reader/Audio/AudioFilesBase.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <stdexcept>

class AudioFilesBasePrepareTests : public AudioTestFixture {};

TEST_F(AudioFilesBasePrepareTests, PrepareOnEmptyDirSucceeds) {
    AudioFilesBase af(tempDir.string());
    EXPECT_NO_THROW(af.prepare());
}

TEST_F(AudioFilesBasePrepareTests, PrepareCreatesCacheDir) {
    AudioFilesBase af(tempDir.string());
    af.prepare();
    EXPECT_TRUE(std::filesystem::is_directory(af.cacheDir()));
}

TEST_F(AudioFilesBasePrepareTests, PrepareCreatesDatabaseFile) {
    AudioFilesBase af(tempDir.string());
    af.prepare();
    const auto dbPath = std::filesystem::path(af.cacheDir()) / "meta.db";
    EXPECT_TRUE(std::filesystem::exists(dbPath));
}

TEST_F(AudioFilesBasePrepareTests, PrepareThrowsOnMissingDir) {
    const auto missing = tempDir / "does_not_exist";
    AudioFilesBase af(missing.string());
    EXPECT_THROW(af.prepare(), std::runtime_error);
}

TEST_F(AudioFilesBasePrepareTests, PrepareIsIdempotent) {
    createAudio("chapter.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();
    ASSERT_EQ(af.fileCount(), 1);

    EXPECT_NO_THROW(af.prepare());
    EXPECT_EQ(af.fileCount(), 1);
}

TEST_F(AudioFilesBasePrepareTests, SecondPreparePicksUpNewFiles) {
    createAudio("a.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();
    ASSERT_EQ(af.fileCount(), 1);

    createAudio("b.wav", 1.0);
    af.prepare();
    EXPECT_EQ(af.fileCount(), 2);
}

TEST_F(AudioFilesBasePrepareTests, PrepareOnEmptyDirGivesEmptyBook) {
    AudioFilesBase af(tempDir.string());
    af.prepare();
    EXPECT_EQ(af.fileCount(), 0);
    EXPECT_DOUBLE_EQ(af.totalSeconds(), 0.0);
    EXPECT_TRUE(af.allFiles().empty());
}

TEST_F(AudioFilesBasePrepareTests, PrepareIndexesSingleFile) {
    createAudio("chapter.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();

    ASSERT_EQ(af.fileCount(), 1);
    const FileInfo fi = af.getFile(0);
    EXPECT_EQ(fi.index, 0);
    EXPECT_EQ(fi.relPath, "chapter.wav");
    EXPECT_NEAR(fi.duration, 1.0, 0.05);
}

TEST_F(AudioFilesBasePrepareTests, PreparePersistsAcrossInstances) {
    createAudio("chapter.wav", 1.0);

    {
        AudioFilesBase af(tempDir.string());
        af.prepare();
        af.savePosition("listen", 0.42);
    }

    AudioFilesBase af2(tempDir.string());
    af2.prepare();
    EXPECT_EQ(af2.fileCount(), 1);
    EXPECT_NEAR(af2.loadPosition("listen"), 0.42, 1e-6);
}

TEST_F(AudioFilesBasePrepareTests, SecondPrepareDoesNotRecreateDatabase) {
    // After prepare(), the DB file must survive a subsequent prepare() call
    // (i.e. it is refreshed, not dropped and recreated).
    createAudio("chapter.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();
    af.setBookMeta("marker", "value");

    af.prepare();
    EXPECT_EQ(af.bookMeta("marker"), "value");
}
