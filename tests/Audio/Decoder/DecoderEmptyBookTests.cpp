#include "Audio/fixtures/AudioTestFixture.hpp"
#include "reader/Audio/Decoder.hpp"

#include <gtest/gtest.h>

#include <vector>

class DecoderEmptyBookTests : public AudioTestFixture {};

// An empty book is produced by calling prepareBook() on a directory that
// contains no audio files. The decoder is expected to be immediately
// finished and all operations to be safe no-ops.

TEST_F(DecoderEmptyBookTests, EmptyBookFinishedAtConstruction) {
    prepareBook();

    Decoder decoder(*audioFiles);
    EXPECT_TRUE(decoder.finished());
    EXPECT_DOUBLE_EQ(decoder.getPosition(), 0.0);
    EXPECT_DOUBLE_EQ(decoder.totalTime(), 0.0);
}

TEST_F(DecoderEmptyBookTests, DecodeOnEmptyBookReturnsEmpty) {
    prepareBook();

    Decoder decoder(*audioFiles);
    auto samples = decoder.decodeNext(1.0);

    EXPECT_TRUE(samples.empty());
    EXPECT_TRUE(decoder.finished());
    EXPECT_DOUBLE_EQ(decoder.getPosition(), 0.0);
}

TEST_F(DecoderEmptyBookTests, DecodeAfterFinishOnEmptyBookReturnsEmpty) {
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.decodeNext(1.0);
    auto samples = decoder.decodeNext(1.0);

    EXPECT_TRUE(samples.empty());
}

TEST_F(DecoderEmptyBookTests, SeekOnEmptyBookStaysAtZero) {
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.seekTo(5.0, true);

    EXPECT_TRUE(decoder.finished());
    EXPECT_DOUBLE_EQ(decoder.getPosition(), 0.0);
}

TEST_F(DecoderEmptyBookTests, JumpOnEmptyBookStaysAtZero) {
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.jump_forward(1.0, true);
    EXPECT_TRUE(decoder.finished());
    EXPECT_DOUBLE_EQ(decoder.getPosition(), 0.0);

    decoder.jump_back(1.0, true);
    EXPECT_TRUE(decoder.finished());
    EXPECT_DOUBLE_EQ(decoder.getPosition(), 0.0);
}

TEST_F(DecoderEmptyBookTests, ResetOnEmptyBookStaysFinished) {
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.reset();

    EXPECT_TRUE(decoder.finished());
    EXPECT_DOUBLE_EQ(decoder.getPosition(), 0.0);
}

TEST_F(DecoderEmptyBookTests, CurrentFilePosOnEmptyBookIsSentinel) {
    prepareBook();

    Decoder decoder(*audioFiles);
    auto [idx, pos] = decoder.currentFilePos();

    EXPECT_EQ(idx, -1);
    EXPECT_DOUBLE_EQ(pos, 0.0);
}
