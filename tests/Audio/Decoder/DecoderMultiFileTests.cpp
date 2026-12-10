#include "Audio/fixtures/AudioTestFixture.hpp"
#include "reader/Audio/Decoder.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <vector>

// Assumes AudioFilesBase orders files lexicographically.
class DecoderMultiFileTests : public AudioTestFixture {};

// ---------------------------------------------------------------
// totalTime across multiple files
// ---------------------------------------------------------------

TEST_F(DecoderMultiFileTests, TotalTimeIsSumOfFiles) {
    createAudio("chapter1.wav", 1.0);
    createAudio("chapter2.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    EXPECT_NEAR(decoder.totalTime(), 2.0, 0.05);
}

TEST_F(DecoderMultiFileTests, TotalTimeThreeFiles) {
    createAudio("a.wav", 1.0);
    createAudio("b.wav", 2.0);
    createAudio("c.wav", 0.5);
    prepareBook();

    Decoder decoder(*audioFiles);
    EXPECT_NEAR(decoder.totalTime(), 3.5, 0.10);
}

// ---------------------------------------------------------------
// Decoding across file boundaries
// ---------------------------------------------------------------

TEST_F(DecoderMultiFileTests, DecodeAcrossFileBoundary) {
    createAudio("chapter1.wav", 1.0);
    createAudio("chapter2.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    auto samples = decoder.decodeNext(1.5);

    EXPECT_NEAR(static_cast<double>(samples.size()) / 16000.0, 1.5, 0.05);
    EXPECT_NEAR(decoder.getPosition(), 1.5, 0.05);
    EXPECT_FALSE(decoder.finished());
}

TEST_F(DecoderMultiFileTests, DecodeAllFilesFinishes) {
    createAudio("chapter1.wav", 1.0);
    createAudio("chapter2.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    auto samples = decoder.decodeNext(10.0);

    EXPECT_NEAR(static_cast<double>(samples.size()) / 16000.0, 2.0, 0.10);
    EXPECT_NEAR(decoder.getPosition(), 2.0, 0.05);
    EXPECT_TRUE(decoder.finished());
}

TEST_F(DecoderMultiFileTests, DecodeExactlyFirstFileDoesNotFinish) {
    // Consuming the first file exactly should leave the decoder ready to
    // continue with the second file, not mark itself as finished.
    createAudio("chapter1.wav", 1.0);
    createAudio("chapter2.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    auto samples = decoder.decodeNext(1.0);

    EXPECT_NEAR(static_cast<double>(samples.size()) / 16000.0, 1.0, 0.02);
    EXPECT_FALSE(decoder.finished());
}

TEST_F(DecoderMultiFileTests, DecodeChunksAcrossFiles) {
    createAudio("chapter1.wav", 1.0);
    createAudio("chapter2.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);

    std::vector<float> all;
    while (!decoder.finished()) {
        auto s = decoder.decodeNext(0.25);
        all.insert(all.end(), s.begin(), s.end());
        if (s.empty())
            break;
    }

    EXPECT_NEAR(static_cast<double>(all.size()) / 16000.0, 2.0, 0.10);
    EXPECT_TRUE(decoder.finished());
}

TEST_F(DecoderMultiFileTests, TenSmallFilesDecodedInOneCall) {
    for (int i = 0; i < 10; ++i) {
        char name[32];
        std::snprintf(name, sizeof(name), "chapter%02d.wav", i);
        createAudio(name, 0.2);
    }
    prepareBook();

    Decoder decoder(*audioFiles);
    auto samples = decoder.decodeNext(10.0);

    EXPECT_NEAR(static_cast<double>(samples.size()) / 16000.0, 2.0, 0.10);
    EXPECT_TRUE(decoder.finished());
}

// ---------------------------------------------------------------
// currentFilePos: boundaries
// ---------------------------------------------------------------

TEST_F(DecoderMultiFileTests, CurrentFilePosInFirstFile) {
    createAudio("chapter1.wav", 1.0);
    createAudio("chapter2.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.decodeNext(0.5);

    auto [idx, pos] = decoder.currentFilePos();
    EXPECT_EQ(idx, 0);
    EXPECT_NEAR(pos, 0.5, 0.03);
}

TEST_F(DecoderMultiFileTests, CurrentFilePosInSecondFile) {
    createAudio("chapter1.wav", 1.0);
    createAudio("chapter2.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.decodeNext(1.3);

    auto [idx, pos] = decoder.currentFilePos();
    EXPECT_EQ(idx, 1);
    EXPECT_NEAR(pos, 0.3, 0.08);
}

TEST_F(DecoderMultiFileTests, CurrentFilePosAfterFinish) {
    createAudio("chapter1.wav", 1.0);
    createAudio("chapter2.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.decodeNext(10.0);
    ASSERT_TRUE(decoder.finished());

    auto [idx, pos] = decoder.currentFilePos();
    EXPECT_EQ(idx, 1);
    EXPECT_NEAR(pos, 1.0, 0.05);
}

// ---------------------------------------------------------------
// Seek / jump across files
// ---------------------------------------------------------------

TEST_F(DecoderMultiFileTests, SeekToSecondFile) {
    createAudio("chapter1.wav", 1.0);
    createAudio("chapter2.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.seekTo(1.5, true);

    EXPECT_NEAR(decoder.getPosition(), 1.5, 0.05);
    EXPECT_FALSE(decoder.finished());

    auto [idx, pos] = decoder.currentFilePos();
    EXPECT_EQ(idx, 1);
    EXPECT_NEAR(pos, 0.5, 0.05);
}

TEST_F(DecoderMultiFileTests, JumpForwardAcrossFiles) {
    createAudio("chapter1.wav", 1.0);
    createAudio("chapter2.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.jump_forward(1.5, true);

    EXPECT_NEAR(decoder.getPosition(), 1.5, 0.05);
    auto [idx, _] = decoder.currentFilePos();
    EXPECT_EQ(idx, 1);
}

TEST_F(DecoderMultiFileTests, JumpBackAcrossFiles) {
    createAudio("chapter1.wav", 1.0);
    createAudio("chapter2.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.seekTo(1.5, true);
    decoder.jump_back(0.8, true);

    EXPECT_NEAR(decoder.getPosition(), 0.7, 0.05);
    auto [idx, _] = decoder.currentFilePos();
    EXPECT_EQ(idx, 0);
}

TEST_F(DecoderMultiFileTests, ResetReturnsToFirstFile) {
    createAudio("chapter1.wav", 1.0);
    createAudio("chapter2.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.decodeNext(1.5);
    decoder.reset();

    EXPECT_DOUBLE_EQ(decoder.getPosition(), 0.0);
    auto [idx, pos] = decoder.currentFilePos();
    EXPECT_EQ(idx, 0);
    EXPECT_NEAR(pos, 0.0, 0.02);
}

TEST_F(DecoderMultiFileTests, DecodeExactlyTotalTime) {
    // Consuming the whole book in a single call should either finish
    // immediately or leave finished() false until the next probe. Both are
    // acceptable; the follow-up call must set the flag and return empty.
    createAudio("chapter1.wav", 1.0);
    createAudio("chapter2.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    auto samples = decoder.decodeNext(decoder.totalTime());

    EXPECT_NEAR(static_cast<double>(samples.size()) / 16000.0, 2.0, 0.05);

    if (!decoder.finished()) {
        auto tail = decoder.decodeNext(0.1);
        EXPECT_TRUE(tail.empty());
        EXPECT_TRUE(decoder.finished());
    }
}

TEST_F(DecoderMultiFileTests, SeekToExactFileBoundary) {
    // Seeking to the exact boundary between two files is ambiguous; both
    // (0, 1.0) and (1, 0.0) are acceptable local positions. What must hold
    // is that the global position is 1.0 and the book is not finished.
    createAudio("chapter1.wav", 1.0);
    createAudio("chapter2.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.seekTo(1.0, true);

    EXPECT_NEAR(decoder.getPosition(), 1.0, 0.02);
    EXPECT_FALSE(decoder.finished());

    auto [idx, pos] = decoder.currentFilePos();
    EXPECT_TRUE(idx == 0 || idx == 1);
}

TEST_F(DecoderMultiFileTests, CurrentFilePosAfterSeekToEndFromMiddleIsConsistent) {
    // After seek-to-end from mid-book, currentFilePos() must point into the
    // last file (or the -1 sentinel if no file was ever opened), never
    // report a local position that exceeds that file's own duration.
    createAudio("chapter1.wav", 1.0);
    createAudio("chapter2.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.decodeNext(0.5);
    decoder.seekTo(decoder.totalTime(), true);

    ASSERT_TRUE(decoder.finished());

    auto [idx, pos] = decoder.currentFilePos();
    ASSERT_EQ(idx, 1);
    EXPECT_LE(pos, 1.0 + 0.05);
}

TEST_F(DecoderMultiFileTests, DecodeExactlyTotalTime) {
    // Consuming the whole book in a single call must either finish
    // immediately or on the following probe; both are acceptable, but the
    // follow-up call must set finished() and return empty.
    createAudio("chapter1.wav", 1.0);
    createAudio("chapter2.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    auto samples = decoder.decodeNext(decoder.totalTime());

    EXPECT_NEAR(static_cast<double>(samples.size()) / 16000.0, 2.0, 0.05);

    if (!decoder.finished()) {
        auto tail = decoder.decodeNext(0.1);
        EXPECT_TRUE(tail.empty());
        EXPECT_TRUE(decoder.finished());
    }
}

TEST_F(DecoderMultiFileTests, SeekToExactFileBoundary) {
    // The boundary between two files is ambiguous: (0, 1.0) and (1, 0.0)
    // are both correct local positions. What must hold is that global
    // position is 1.0 and the book is not finished.
    createAudio("chapter1.wav", 1.0);
    createAudio("chapter2.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.seekTo(1.0, true);

    EXPECT_NEAR(decoder.getPosition(), 1.0, 0.02);
    EXPECT_FALSE(decoder.finished());

    auto [idx, pos] = decoder.currentFilePos();
    EXPECT_TRUE(idx == 0 || idx == 1);
    EXPECT_LE(pos, 1.05);
}

TEST_F(DecoderMultiFileTests, InexactSeekAcrossFileBoundary) {
    // Inexact seek to a target in the second file must land near that
    // target even though the file switch is involved.
    createAudio("chapter1.wav", 1.0);
    createAudio("chapter2.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.seekTo(1.5, /*exact=*/false);

    EXPECT_NEAR(decoder.getPosition(), 1.5, 0.10);
    EXPECT_FALSE(decoder.finished());

    auto [idx, pos] = decoder.currentFilePos();
    EXPECT_EQ(idx, 1);
    EXPECT_NEAR(pos, 0.5, 0.10);
}
