#include "Audio/fixtures/AudioTestFixture.hpp"
#include "reader/Audio/AudioFilesBase.hpp"

#include <gtest/gtest.h>

#include <stdexcept>

class AudioFilesBaseQueryTests : public AudioTestFixture {};

TEST_F(AudioFilesBaseQueryTests, QueriesWithoutPrepareThrow) {
    AudioFilesBase af(tempDir.string());
    EXPECT_THROW(af.fileCount(), std::runtime_error);
    EXPECT_THROW(af.getFile(0), std::runtime_error);
    EXPECT_THROW(af.allFiles(), std::runtime_error);
    EXPECT_THROW(af.totalSeconds(), std::runtime_error);
    EXPECT_THROW(af.absoluteStartTime(0), std::runtime_error);
    EXPECT_THROW(af.locateByTime(0.0), std::runtime_error);
}

TEST_F(AudioFilesBaseQueryTests, GetFileNegativeIndexThrows) {
    createAudio("chapter.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();
    EXPECT_THROW(af.getFile(-1), std::runtime_error);
}

TEST_F(AudioFilesBaseQueryTests, GetFileOutOfRangeThrows) {
    createAudio("chapter.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();
    EXPECT_THROW(af.getFile(1), std::runtime_error);
}

TEST_F(AudioFilesBaseQueryTests, GetFileReturnsPopulatedFields) {
    createAudio("chapter.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();

    const FileInfo fi = af.getFile(0);
    EXPECT_EQ(fi.index, 0);
    EXPECT_EQ(fi.relPath, "chapter.wav");
    EXPECT_NEAR(fi.duration, 1.0, 0.05);
    EXPECT_GT(fi.sampleRate, 0);
    EXPECT_GT(fi.channels, 0);
    EXPECT_FALSE(fi.codec.empty());
    EXPECT_GT(fi.size, 0);
    EXPECT_GT(fi.mtime, 0);
    EXPECT_GE(fi.id, 0);
}

TEST_F(AudioFilesBaseQueryTests, AllFilesMatchesFileCount) {
    createAudio("a.wav", 0.5);
    createAudio("b.wav", 0.5);
    createAudio("c.wav", 0.5);
    AudioFilesBase af(tempDir.string());
    af.prepare();

    EXPECT_EQ(static_cast<int>(af.allFiles().size()), af.fileCount());
}

TEST_F(AudioFilesBaseQueryTests, AllFilesIsOrderedByIndex) {
    createAudio("a.wav", 0.5);
    createAudio("b.wav", 0.5);
    createAudio("c.wav", 0.5);
    AudioFilesBase af(tempDir.string());
    af.prepare();

    const auto files = af.allFiles();
    ASSERT_EQ(files.size(), 3U);
    for (std::size_t i = 0; i < files.size(); ++i) {
        EXPECT_EQ(files[i].index, static_cast<int>(i));
    }
}

TEST_F(AudioFilesBaseQueryTests, TotalSecondsSumsDurations) {
    createAudio("a.wav", 1.0);
    createAudio("b.wav", 1.0);
    createAudio("c.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();

    EXPECT_NEAR(af.totalSeconds(), 3.0, 0.10);
}

TEST_F(AudioFilesBaseQueryTests, TotalSecondsOnEmptyBookIsZero) {
    AudioFilesBase af(tempDir.string());
    af.prepare();
    EXPECT_DOUBLE_EQ(af.totalSeconds(), 0.0);
}

TEST_F(AudioFilesBaseQueryTests, AbsoluteStartTimeZeroIsFirstFile) {
    createAudio("a.wav", 1.0);
    createAudio("b.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();

    EXPECT_DOUBLE_EQ(af.absoluteStartTime(0), 0.0);
}

TEST_F(AudioFilesBaseQueryTests, AbsoluteStartTimeIsSumOfPrecedingDurations) {
    createAudio("a.wav", 1.0);
    createAudio("b.wav", 1.0);
    createAudio("c.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();

    EXPECT_NEAR(af.absoluteStartTime(1), 1.0, 0.05);
    EXPECT_NEAR(af.absoluteStartTime(2), 2.0, 0.10);
    EXPECT_NEAR(af.absoluteStartTime(3), af.totalSeconds(), 0.10);
}

TEST_F(AudioFilesBaseQueryTests, AbsoluteStartTimeOnEmptyBookIsZero) {
    AudioFilesBase af(tempDir.string());
    af.prepare();
    EXPECT_DOUBLE_EQ(af.absoluteStartTime(0), 0.0);
    EXPECT_DOUBLE_EQ(af.absoluteStartTime(-1), 0.0);
}

TEST_F(AudioFilesBaseQueryTests, AbsoluteStartTimeNegativeIndexIsZero) {
    // idx < negative matches no rows, SUM returns NULL, COALESCE turns it
    // into 0.0. Documented behavior for a caller that forgot to check.
    createAudio("a.wav", 1.0);
    createAudio("b.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();

    EXPECT_DOUBLE_EQ(af.absoluteStartTime(-1), 0.0);
    EXPECT_DOUBLE_EQ(af.absoluteStartTime(-1000), 0.0);
}
