#include "reader/audio/AudioCache.hpp"
#include "reader/audio/AudioDecoder.hpp"
#include "reader/audio/AudioLibraryDatabase.hpp"

#include "AudioFixtures.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using reader::test::TempDirectory;

namespace {

class AudioDecoderTest : public ::testing::Test {
  public:
    TempDirectory tempDir_;

  protected:
    void SetUp() override {
        db_ = std::make_unique<AudioLibraryDatabase>((tempDir_.path() / "library.db").string());
    }
    void TearDown() override { db_.reset(); }

    std::string bookDir() const { return tempDir_.path().string(); }
    std::string bookPath() const { return fs::absolute(tempDir_.path()).string(); }

    std::unique_ptr<AudioLibraryDatabase> db_;
};

void primeCache(const std::string& dir, AudioLibraryDatabase& db) {
    AudioDecoder d(dir, db);
    d.prepare();
    d.decodeAll();
}

} // namespace

// ===========================================================================
//  CONSTRUCTOR
// ===========================================================================

TEST_F(AudioDecoderTest, ThrowsIfDirectoryDoesNotExist) {
    const fs::path missing = tempDir_.path() / "does_not_exist";
    EXPECT_THROW(AudioDecoder(missing.string(), *db_), std::runtime_error);
}

TEST_F(AudioDecoderTest, ThrowsIfPathIsRegularFile) {
    const fs::path f = tempDir_.file("not_a_dir.txt");
    reader::test::writeGarbage(f, 16);
    EXPECT_THROW(AudioDecoder(f.string(), *db_), std::runtime_error);
}

TEST_F(AudioDecoderTest, ThrowsOnEmptyStringPath) {
    EXPECT_THROW(AudioDecoder("", *db_), std::runtime_error);
}

TEST_F(AudioDecoderTest, AcceptsEmptyDirectoryWithoutTouchingDb) {
    EXPECT_NO_THROW({ AudioDecoder d(bookDir(), *db_); });
    EXPECT_FALSE(db_->findBook(bookPath()).has_value());
}

TEST_F(AudioDecoderTest, AcceptsDirectoryWithTrailingSlash) {
    EXPECT_NO_THROW({ AudioDecoder d(bookDir() + "/", *db_); });
}

// ===========================================================================
//  ГЕТТЕРЫ (initial)
// ===========================================================================

TEST_F(AudioDecoderTest, InitialGettersReturnZero) {
    AudioDecoder d(bookDir(), *db_);
    EXPECT_EQ(d.bookId(), -1);
    EXPECT_EQ(d.totalFiles(), 0u);
    EXPECT_EQ(d.decodedFilesCount(), 0u);
    EXPECT_EQ(d.decodedSamples(), 0);
    EXPECT_DOUBLE_EQ(d.decodedSeconds(), 0.0);
    EXPECT_TRUE(d.isComplete()); // нечего декодировать
}

// ===========================================================================
//  PREPARE — basics
// ===========================================================================

TEST_F(AudioDecoderTest, PrepareThrowsOnEmptyDirectory) {
    AudioDecoder d(bookDir(), *db_);
    EXPECT_THROW(d.prepare(), std::runtime_error);
    EXPECT_FALSE(db_->findBook(bookPath()).has_value());
}

TEST_F(AudioDecoderTest, PrepareThrowsIfOnlyNonAudioFiles) {
    reader::test::writeGarbage(tempDir_.file("readme.txt"), 32);
    reader::test::writeGarbage(tempDir_.file("script.py"), 32);
    reader::test::writeGarbage(tempDir_.file("Makefile"), 32);

    AudioDecoder d(bookDir(), *db_);
    EXPECT_THROW(d.prepare(), std::runtime_error);
}

TEST_F(AudioDecoderTest, PrepareThrowsIfExtensionKnownButContentBroken) {
    reader::test::writeGarbage(tempDir_.file("broken.wav"), 4096);
    AudioDecoder d(bookDir(), *db_);
    EXPECT_THROW(d.prepare(), std::runtime_error);
}

TEST_F(AudioDecoderTest, PrepareSingleWav) {
    reader::test::writeSineWav(tempDir_.file("a.wav"), 0.5);

    AudioDecoder d(bookDir(), *db_);
    ASSERT_NO_THROW(d.prepare());

    EXPECT_EQ(d.decodedSamples(), 0);
    EXPECT_EQ(d.decodedFilesCount(), 0u);
    EXPECT_FALSE(d.isComplete());
    EXPECT_EQ(d.totalFiles(), 1u);
    EXPECT_GE(d.bookId(), 0);

    auto book = db_->findBook(bookPath());
    ASSERT_TRUE(book.has_value());
    EXPECT_EQ(book->id, d.bookId());
    EXPECT_EQ(book->fileCount, 1);
    EXPECT_EQ(book->totalDurationSamples, 0);

    auto files = db_->getFilesForBook(book->id);
    ASSERT_EQ(files.size(), 1u);
    EXPECT_EQ(files[0].bookId, book->id);
    EXPECT_FALSE(files[0].isDecoded);
    EXPECT_EQ(files[0].fileOrder, 1);
    EXPECT_GT(files[0].fileSize, 0);
    EXPECT_EQ(files[0].durationSamples, 0);
    EXPECT_EQ(files[0].startSample, 0);
    EXPECT_EQ(files[0].endSample, 0);
}

// ===========================================================================
//  PREPARE — natural sort
// ===========================================================================

TEST_F(AudioDecoderTest, NaturalSortTracksByNumber) {
    reader::test::writeSineWav(tempDir_.file("track1.wav"), 0.1);
    reader::test::writeSineWav(tempDir_.file("track2.wav"), 0.1);
    reader::test::writeSineWav(tempDir_.file("track10.wav"), 0.1);

    AudioDecoder d(bookDir(), *db_);
    ASSERT_NO_THROW(d.prepare());
    auto files = db_->getFilesForBook(d.bookId());
    ASSERT_EQ(files.size(), 3u);
    EXPECT_EQ(fs::path(files[0].path).filename().string(), "track1.wav");
    EXPECT_EQ(fs::path(files[1].path).filename().string(), "track2.wav");
    EXPECT_EQ(fs::path(files[2].path).filename().string(), "track10.wav");
}

TEST_F(AudioDecoderTest, SortHandlesVeryLargeNumbers) {
    reader::test::writeSineWav(tempDir_.file("99.wav"), 0.05);
    reader::test::writeSineWav(tempDir_.file("9999999999.wav"), 0.05);

    AudioDecoder d(bookDir(), *db_);
    ASSERT_NO_THROW(d.prepare());
    auto files = db_->getFilesForBook(d.bookId());
    ASSERT_EQ(files.size(), 2u);
    EXPECT_EQ(fs::path(files[0].path).filename().string(), "99.wav");
    EXPECT_EQ(fs::path(files[1].path).filename().string(), "9999999999.wav");
}

// ===========================================================================
//  PREPARE — extension filter
// ===========================================================================

TEST_F(AudioDecoderTest, IgnoresFilesWithoutExtension) {
    reader::test::writeSineWav(tempDir_.file("noext"), 0.1);
    reader::test::writeSineWav(tempDir_.file("real.wav"), 0.1);
    AudioDecoder d(bookDir(), *db_);
    ASSERT_NO_THROW(d.prepare());
    EXPECT_EQ(d.totalFiles(), 1u);
}

TEST_F(AudioDecoderTest, AcceptsUpperCaseExtension) {
    reader::test::writeSineWav(tempDir_.file("a.WAV"), 0.1);
    AudioDecoder d(bookDir(), *db_);
    ASSERT_NO_THROW(d.prepare());
    EXPECT_EQ(d.totalFiles(), 1u);
}

TEST_F(AudioDecoderTest, IgnoresSubdirectories) {
    reader::test::writeSineWav(tempDir_.file("a.wav"), 0.1);
    fs::create_directory(tempDir_.file("subdir"));
    reader::test::writeSineWav(tempDir_.file("subdir/b.wav"), 0.1);
    AudioDecoder d(bookDir(), *db_);
    ASSERT_NO_THROW(d.prepare());
    EXPECT_EQ(d.totalFiles(), 1u);
}

TEST_F(AudioDecoderTest, SkipsMp4WithoutAudioStream) {
    if (!reader::test::ffmpegAvailable())
        GTEST_SKIP() << "ffmpeg not available";
    ASSERT_TRUE(reader::test::writeVideoOnlyMp4(tempDir_.file("video.mp4")));
    reader::test::writeSineWav(tempDir_.file("audio.wav"), 0.2);
    AudioDecoder d(bookDir(), *db_);
    ASSERT_NO_THROW(d.prepare());
    EXPECT_EQ(d.totalFiles(), 1u);
}

TEST_F(AudioDecoderTest, KeepsMp4WithAudioStream) {
    if (!reader::test::ffmpegAvailable())
        GTEST_SKIP() << "ffmpeg not available";
    ASSERT_TRUE(reader::test::writeMp4WithAudio(tempDir_.file("av.mp4")));
    AudioDecoder d(bookDir(), *db_);
    ASSERT_NO_THROW(d.prepare());
    EXPECT_EQ(d.totalFiles(), 1u);
}

TEST_F(AudioDecoderTest, MultipleExtensionsAllProcessed) {
    if (!reader::test::ffmpegAvailable())
        GTEST_SKIP() << "ffmpeg not available";
    reader::test::writeSineWav(tempDir_.file("base.wav"), 0.2);
    ASSERT_TRUE(reader::test::convertWithFfmpeg(tempDir_.file("base.wav"), tempDir_.file("b.mp3")));
    ASSERT_TRUE(
        reader::test::convertWithFfmpeg(tempDir_.file("base.wav"), tempDir_.file("c.flac")));
    ASSERT_TRUE(reader::test::convertWithFfmpeg(tempDir_.file("base.wav"), tempDir_.file("d.ogg")));
    AudioDecoder d(bookDir(), *db_);
    ASSERT_NO_THROW(d.prepare());
    EXPECT_EQ(d.totalFiles(), 4u);
}

// ===========================================================================
//  PREPARE — cache invalidation
// ===========================================================================

TEST_F(AudioDecoderTest, PrepareIsIdempotentForUnchangedFiles) {
    reader::test::writeSineWav(tempDir_.file("a.wav"), 0.2);
    primeCache(bookDir(), *db_);
    auto book1 = db_->findBook(bookPath());
    ASSERT_TRUE(book1.has_value());
    auto files1 = db_->getFilesForBook(book1->id);
    const auto id1 = files1[0].id;

    AudioDecoder d2(bookDir(), *db_);
    ASSERT_NO_THROW(d2.prepare());
    auto files2 = db_->getFilesForBook(book1->id);
    EXPECT_EQ(files2[0].id, id1);
    EXPECT_TRUE(files2[0].isDecoded);
}

TEST_F(AudioDecoderTest, CacheInvalidatedWhenFileSizeChanges) {
    reader::test::writeSineWav(tempDir_.file("a.wav"), 0.2);
    primeCache(bookDir(), *db_);
    reader::test::writeSineWav(tempDir_.file("a.wav"), 1.0);

    AudioDecoder d(bookDir(), *db_);
    ASSERT_NO_THROW(d.prepare());
    EXPECT_DOUBLE_EQ(d.decodedSeconds(), 0.0);
    auto files = db_->getFilesForBook(d.bookId());
    EXPECT_FALSE(files[0].isDecoded);
}

TEST_F(AudioDecoderTest, CacheInvalidatedWhenMtimeChanges) {
    reader::test::writeSineWav(tempDir_.file("a.wav"), 0.2);
    primeCache(bookDir(), *db_);
    const auto now = reader::test::fileMtimeSeconds(tempDir_.file("a.wav"));
    reader::test::setFileMtime(tempDir_.file("a.wav"), now - 100);

    AudioDecoder d(bookDir(), *db_);
    ASSERT_NO_THROW(d.prepare());
    EXPECT_DOUBLE_EQ(d.decodedSeconds(), 0.0);
    EXPECT_FALSE(db_->getFilesForBook(d.bookId())[0].isDecoded);
}

TEST_F(AudioDecoderTest, CacheContiguousPrefixInvalidation) {
    reader::test::writeSineWav(tempDir_.file("a.wav"), 0.2);
    reader::test::writeSineWav(tempDir_.file("b.wav"), 0.2);
    reader::test::writeSineWav(tempDir_.file("c.wav"), 0.2);
    primeCache(bookDir(), *db_);

    const auto now = reader::test::fileMtimeSeconds(tempDir_.file("b.wav"));
    reader::test::setFileMtime(tempDir_.file("b.wav"), now - 100);

    AudioDecoder d(bookDir(), *db_);
    ASSERT_NO_THROW(d.prepare());
    auto files = db_->getFilesForBook(d.bookId());
    ASSERT_EQ(files.size(), 3u);
    EXPECT_TRUE(files[0].isDecoded);
    EXPECT_FALSE(files[1].isDecoded);
    EXPECT_FALSE(files[2].isDecoded);
    EXPECT_NEAR(d.decodedSeconds(), 0.2, 0.05);
}

TEST_F(AudioDecoderTest, CacheInvalidatedWhenCacheFileDeleted) {
    reader::test::writeSineWav(tempDir_.file("a.wav"), 0.2);
    primeCache(bookDir(), *db_);
    const auto cachePath =
        reader::audio::getCacheFilePath(bookDir(), fs::absolute(tempDir_.file("a.wav")).string());
    ASSERT_TRUE(fs::exists(cachePath));
    fs::remove(cachePath);
    AudioDecoder d(bookDir(), *db_);
    ASSERT_NO_THROW(d.prepare());
    EXPECT_FALSE(db_->getFilesForBook(d.bookId())[0].isDecoded);
}

TEST_F(AudioDecoderTest, CacheInvalidatedWhenCacheFileTruncated) {
    reader::test::writeSineWav(tempDir_.file("a.wav"), 0.2);
    primeCache(bookDir(), *db_);
    const auto cachePath =
        reader::audio::getCacheFilePath(bookDir(), fs::absolute(tempDir_.file("a.wav")).string());
    fs::resize_file(cachePath, 4);
    AudioDecoder d(bookDir(), *db_);
    ASSERT_NO_THROW(d.prepare());
    EXPECT_FALSE(db_->getFilesForBook(d.bookId())[0].isDecoded);
}

TEST_F(AudioDecoderTest, DeletedFilesAreRemovedFromDbAndCache) {
    reader::test::writeSineWav(tempDir_.file("a.wav"), 0.2);
    reader::test::writeSineWav(tempDir_.file("b.wav"), 0.2);
    primeCache(bookDir(), *db_);
    const int64_t bid = db_->findBook(bookPath())->id;
    const std::string removedPath = fs::absolute(tempDir_.file("b.wav")).string();
    const auto removedCache = reader::audio::getCacheFilePath(bookDir(), removedPath);
    ASSERT_TRUE(fs::exists(removedCache));

    fs::remove(tempDir_.file("b.wav"));

    AudioDecoder d(bookDir(), *db_);
    ASSERT_NO_THROW(d.prepare());
    auto after = db_->getFilesForBook(bid);
    ASSERT_EQ(after.size(), 1u);
    EXPECT_FALSE(fs::exists(removedCache));
}

TEST_F(AudioDecoderTest, InsertingFileInMiddleInvalidatesCache) {
    reader::test::writeSineWav(tempDir_.file("a.wav"), 0.2);
    reader::test::writeSineWav(tempDir_.file("c.wav"), 0.2);
    primeCache(bookDir(), *db_);
    reader::test::writeSineWav(tempDir_.file("b.wav"), 0.2);

    AudioDecoder d(bookDir(), *db_);
    ASSERT_NO_THROW(d.prepare());
    auto files = db_->getFilesForBook(d.bookId());
    ASSERT_EQ(files.size(), 3u);
    EXPECT_TRUE(files[0].isDecoded);
    EXPECT_FALSE(files[1].isDecoded);
    EXPECT_FALSE(files[2].isDecoded);
}

// ===========================================================================
//  decodeNext / decodeAll
// ===========================================================================

TEST_F(AudioDecoderTest, DecodeNextThrowsIfPrepareNotCalled) {
    AudioDecoder d(bookDir(), *db_);
    EXPECT_THROW(d.decodeNext(), std::logic_error);
    EXPECT_THROW(d.decodeAll(), std::logic_error);
}

TEST_F(AudioDecoderTest, DecodeNextSequentialAndMonotonic) {
    reader::test::writeSineWav(tempDir_.file("a.wav"), 0.2);
    reader::test::writeSineWav(tempDir_.file("b.wav"), 0.3);
    AudioDecoder d(bookDir(), *db_);
    d.prepare();
    EXPECT_EQ(d.decodedFilesCount(), 0u);
    ASSERT_TRUE(d.decodeNext());
    EXPECT_EQ(d.decodedFilesCount(), 1u);
    EXPECT_NEAR(d.decodedSeconds(), 0.2, 0.02);
    ASSERT_TRUE(d.decodeNext());
    EXPECT_EQ(d.decodedFilesCount(), 2u);
    EXPECT_NEAR(d.decodedSeconds(), 0.5, 0.03);
    EXPECT_FALSE(d.decodeNext());
}

TEST_F(AudioDecoderTest, DecodeAllMaintainsTimelineContinuity) {
    reader::test::writeSineWav(tempDir_.file("a.wav"), 0.1);
    reader::test::writeSineWav(tempDir_.file("b.wav"), 0.1);
    reader::test::writeSineWav(tempDir_.file("c.wav"), 0.1);
    AudioDecoder d(bookDir(), *db_);
    d.prepare();
    d.decodeAll();
    EXPECT_TRUE(d.isComplete());
    EXPECT_NEAR(d.decodedSeconds(), 0.3, 0.05);

    auto files = db_->getFilesForBook(d.bookId());
    ASSERT_EQ(files.size(), 3u);
    for (auto& r : files)
        EXPECT_TRUE(r.isDecoded);
    EXPECT_EQ(files[0].startSample, 0);
    EXPECT_EQ(files[0].endSample, files[1].startSample);
    EXPECT_EQ(files[1].endSample, files[2].startSample);
}

TEST_F(AudioDecoderTest, DecodeAllWritesCacheFile) {
    reader::test::writeSineWav(tempDir_.file("a.wav"), 0.2);
    AudioDecoder d(bookDir(), *db_);
    d.prepare();
    d.decodeAll();
    const auto cachePath =
        reader::audio::getCacheFilePath(bookDir(), fs::absolute(tempDir_.file("a.wav")).string());
    ASSERT_TRUE(fs::exists(cachePath));
    EXPECT_GT(fs::file_size(cachePath), 0u);
}

TEST_F(AudioDecoderTest, DecodeAllUpdatesBookRecord) {
    reader::test::writeSineWav(tempDir_.file("a.wav"), 0.2);
    AudioDecoder d(bookDir(), *db_);
    d.prepare();
    d.decodeAll();

    auto book = db_->findBook(bookPath());
    ASSERT_TRUE(book.has_value());
    EXPECT_EQ(book->fileCount, 1);
    EXPECT_EQ(book->totalDurationSamples, d.decodedSamples());
    EXPECT_GT(book->totalDurationSamples, 0);
}

TEST_F(AudioDecoderTest, PrepareAfterDecodeAllIsNoOp) {
    reader::test::writeSineWav(tempDir_.file("a.wav"), 0.2);
    {
        AudioDecoder d(bookDir(), *db_);
        d.prepare();
        d.decodeAll();
    }
    AudioDecoder d2(bookDir(), *db_);
    ASSERT_NO_THROW(d2.prepare());
    EXPECT_TRUE(d2.isComplete());
    EXPECT_FALSE(d2.decodeNext());
}

TEST_F(AudioDecoderTest, DecodedSamplesMatchesSumOfDurations) {
    reader::test::writeSineWav(tempDir_.file("a.wav"), 0.2);
    reader::test::writeSineWav(tempDir_.file("b.wav"), 0.3);
    AudioDecoder d(bookDir(), *db_);
    d.prepare();
    d.decodeAll();
    auto files = db_->getFilesForBook(d.bookId());
    int64_t sum = 0;
    for (auto& r : files)
        sum += r.durationSamples;
    EXPECT_EQ(d.decodedSamples(), sum);
}

TEST_F(AudioDecoderTest, DecodedSecondsMatchesSamplesToSeconds) {
    reader::test::writeSineWav(tempDir_.file("a.wav"), 0.2);
    AudioDecoder d(bookDir(), *db_);
    d.prepare();
    d.decodeAll();
    EXPECT_DOUBLE_EQ(d.decodedSeconds(), reader::audio::samplesToSeconds(d.decodedSamples()));
}
