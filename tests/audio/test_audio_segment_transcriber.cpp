#include "reader/audio/AudioCache.hpp"
#include "reader/audio/AudioLibraryDatabase.hpp"
#include "reader/audio/AudioSegmentTranscriber.hpp"
#include "reader/audio/AudioTranscriber.hpp"

#include "AudioFixtures.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <filesystem>
#include <limits>
#include <memory>
#include <string>
#include <vector>

#ifndef WHISPER_MODEL_PATH
#define WHISPER_MODEL_PATH ""
#endif

namespace fs = std::filesystem;
using reader::test::TempDirectory;

namespace {

class SegmentTranscriberTest : public ::testing::Test {
  public:
    TempDirectory tempDir_;
    static std::unique_ptr<AudioTranscriber> shared_;

    static void SetUpTestSuite() {
        if (std::string(WHISPER_MODEL_PATH).empty() || !fs::exists(WHISPER_MODEL_PATH))
            return;
        try {
            shared_ = std::make_unique<AudioTranscriber>(WHISPER_MODEL_PATH);
        } catch (...) {
            shared_.reset();
        }
    }
    static void TearDownTestSuite() { shared_.reset(); }

  protected:
    void SetUp() override {
        if (!shared_) {
            GTEST_SKIP() << "Whisper model unavailable at " << WHISPER_MODEL_PATH;
        }
        dbPath_ = tempDir_.file("library.db").string();
        db_ = std::make_unique<AudioLibraryDatabase>(dbPath_);
        bookPath_ = fs::absolute(tempDir_.path()).string();
        bid_ = db_->insertBook(bookPath_, 0, 0, 100);
    }
    void TearDown() override { db_.reset(); }

    void addFile(const std::string& relPath, int64_t start, const std::vector<float>& samples,
                 bool decoded = true) {
        const std::string absPath = (fs::absolute(tempDir_.path()) / relPath).string();
        AudioFileRecord r;
        r.bookId = bid_;
        r.path = absPath;
        r.fileOrder = static_cast<int64_t>(filesAdded_ + 1);
        r.durationSamples = static_cast<int64_t>(samples.size());
        r.startSample = start;
        r.endSample = start + r.durationSamples;
        r.fileSize = 100;
        r.modifiedAt = 200;
        r.isDecoded = decoded;
        db_->insertFile(r);
        if (decoded) {
            reader::test::writeRawFloatCache(
                reader::audio::getCacheFilePath(tempDir_.path(), absPath), samples);
        }
        ++filesAdded_;
    }
    void setBookTotal(int64_t total) { db_->updateBook(bid_, total, filesAdded_, 100); }

    std::unique_ptr<AudioLibraryDatabase> db_;
    std::string dbPath_, bookPath_;
    int64_t bid_ = 0;
    int filesAdded_ = 0;
};

std::unique_ptr<AudioTranscriber> SegmentTranscriberTest::shared_;

std::vector<float> silence(int n) { return std::vector<float>(n, 0.0f); }

} // namespace

// ===========================================================================
//  ВАЛИДАЦИЯ ВХОДА
// ===========================================================================

TEST_F(SegmentTranscriberTest, ThrowsOnNaN) {
    AudioSegmentTranscriber st(bookPath_, *shared_, *db_);
    EXPECT_THROW(st.transcribe(std::nan(""), 1.0), std::invalid_argument);
    EXPECT_THROW(st.transcribe(0.0, std::nan("")), std::invalid_argument);
}

TEST_F(SegmentTranscriberTest, ThrowsOnInfinity) {
    AudioSegmentTranscriber st(bookPath_, *shared_, *db_);
    EXPECT_THROW(st.transcribe(std::numeric_limits<double>::infinity(), 1.0),
                 std::invalid_argument);
    EXPECT_THROW(st.transcribe(0.0, -std::numeric_limits<double>::infinity()),
                 std::invalid_argument);
}

TEST_F(SegmentTranscriberTest, ThrowsOnNegativeStart) {
    AudioSegmentTranscriber st(bookPath_, *shared_, *db_);
    EXPECT_THROW(st.transcribe(-1.0, 1.0), std::out_of_range);
}

TEST_F(SegmentTranscriberTest, ThrowsOnZeroOrNegativeDuration) {
    AudioSegmentTranscriber st(bookPath_, *shared_, *db_);
    EXPECT_THROW(st.transcribe(0.0, 0.0), std::out_of_range);
    EXPECT_THROW(st.transcribe(0.0, -1.0), std::out_of_range);
}

// ===========================================================================
//  BOOK NOT FOUND
// ===========================================================================

TEST_F(SegmentTranscriberTest, BookNotFound) {
    AudioSegmentTranscriber st(tempDir_.file("nope").string(), *shared_, *db_);
    auto r = st.transcribe(0.0, 1.0);
    EXPECT_EQ(r.status, TranscribeStatus::BookNotFound);
}

// ===========================================================================
//  BOUNDS
// ===========================================================================

TEST_F(SegmentTranscriberTest, FullyDecodedPastEndOutOfBounds) {
    addFile("a.wav", 0, silence(16000));
    setBookTotal(16000);
    AudioSegmentTranscriber st(bookPath_, *shared_, *db_);
    auto r = st.transcribe(0.5, 1.0);
    EXPECT_EQ(r.status, TranscribeStatus::OutOfBounds);
    EXPECT_TRUE(r.bookFullyDecoded);
}

TEST_F(SegmentTranscriberTest, PartiallyDecodedPastEndNotDecoded) {
    addFile("a.wav", 0, silence(16000), true);
    addFile("b.wav", 16000, silence(16000), false);
    setBookTotal(16000);
    AudioSegmentTranscriber st(bookPath_, *shared_, *db_);
    auto r = st.transcribe(0.5, 1.0);
    EXPECT_EQ(r.status, TranscribeStatus::NotDecoded);
    EXPECT_FALSE(r.bookFullyDecoded);
}

// ===========================================================================
//  SUCCESS — проверяем статус и отсутствие падения; текст не проверяем,
//  потому что whisper-tiny на тишине недетерминирован
// ===========================================================================

TEST_F(SegmentTranscriberTest, SuccessSingleFile) {
    addFile("a.wav", 0, silence(16000));
    setBookTotal(16000);
    AudioSegmentTranscriber st(bookPath_, *shared_, *db_);
    auto r = st.transcribe(0.25, 0.25);
    EXPECT_EQ(r.status, TranscribeStatus::Success);
    EXPECT_TRUE(r.bookFullyDecoded);
    EXPECT_DOUBLE_EQ(r.decodedSeconds, 1.0);
}

TEST_F(SegmentTranscriberTest, SuccessCrossingFileBoundary) {
    addFile("a.wav", 0, silence(10000));     // [0, 10000)
    addFile("b.wav", 10000, silence(10000)); // [10000, 20000)
    setBookTotal(20000);
    AudioSegmentTranscriber st(bookPath_, *shared_, *db_);
    auto r = st.transcribe(0.5, 0.5); // [8000, 16000) — внутри
    EXPECT_EQ(r.status, TranscribeStatus::Success);
    EXPECT_TRUE(r.bookFullyDecoded);
}

TEST_F(SegmentTranscriberTest, SuccessAtFileStart) {
    addFile("a.wav", 0, silence(16000));
    setBookTotal(16000);
    AudioSegmentTranscriber st(bookPath_, *shared_, *db_);
    auto r = st.transcribe(0.0, 0.5);
    EXPECT_EQ(r.status, TranscribeStatus::Success);
}

// ===========================================================================
//  NOT DECODED — разные сценарии
// ===========================================================================

TEST_F(SegmentTranscriberTest, MissingCacheFileNotDecoded) {
    addFile("a.wav", 0, silence(16000), true);
    setBookTotal(16000);
    const std::string absPath = (fs::absolute(tempDir_.path()) / "a.wav").string();
    fs::remove(reader::audio::getCacheFilePath(tempDir_.path(), absPath));

    AudioSegmentTranscriber st(bookPath_, *shared_, *db_);
    auto r = st.transcribe(0.25, 0.25);
    EXPECT_EQ(r.status, TranscribeStatus::NotDecoded);
}

TEST_F(SegmentTranscriberTest, NonContiguousTimelineNotDecoded) {
    addFile("a.wav", 0, silence(10000));
    addFile("b.wav", 15000, silence(10000)); // разрыв [10000..15000)
    setBookTotal(25000);
    AudioSegmentTranscriber st(bookPath_, *shared_, *db_);
    auto r = st.transcribe(0.5, 1.0);
    EXPECT_EQ(r.status, TranscribeStatus::NotDecoded);
}

TEST_F(SegmentTranscriberTest, UndecodedFileInRangeNotDecoded) {
    addFile("a.wav", 0, silence(16000), true);
    addFile("b.wav", 16000, silence(16000), false);
    setBookTotal(32000);
    AudioSegmentTranscriber st(bookPath_, *shared_, *db_);
    auto r = st.transcribe(1.5, 0.5); // попадает в b.wav
    EXPECT_EQ(r.status, TranscribeStatus::NotDecoded);
}

// ===========================================================================
//  флаги
// ===========================================================================

TEST_F(SegmentTranscriberTest, BookFullyDecodedFlag) {
    addFile("a.wav", 0, silence(16000));
    addFile("b.wav", 16000, silence(16000));
    setBookTotal(32000);
    AudioSegmentTranscriber st(bookPath_, *shared_, *db_);
    auto r = st.transcribe(0.0, 0.5);
    EXPECT_TRUE(r.bookFullyDecoded);
}

TEST_F(SegmentTranscriberTest, BookPartiallyDecodedFlag) {
    addFile("a.wav", 0, silence(16000), true);
    addFile("b.wav", 16000, silence(16000), false);
    setBookTotal(16000);
    AudioSegmentTranscriber st(bookPath_, *shared_, *db_);
    auto r = st.transcribe(0.0, 0.5);
    EXPECT_FALSE(r.bookFullyDecoded);
}

TEST_F(SegmentTranscriberTest, DecodedSecondsReflectsTotal) {
    addFile("a.wav", 0, silence(32000));
    setBookTotal(32000);
    AudioSegmentTranscriber st(bookPath_, *shared_, *db_);
    auto r = st.transcribe(0.0, 0.5);
    EXPECT_DOUBLE_EQ(r.decodedSeconds, reader::audio::samplesToSeconds(32000));
}
