#include "Audio/fixtures/AudioTestFixture.hpp"
#include "reader/Audio/Decoder.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <stdexcept>

class DecoderSeekTests : public AudioTestFixture {};

// ------------------------------------------------------------
// seekTo: базовые сценарии
// ------------------------------------------------------------

TEST_F(DecoderSeekTests, SeekToMiddleExact) {
    createAudio("chapter.wav", 2.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.seekTo(0.5, /*exact=*/true);

    EXPECT_NEAR(decoder.getPosition(), 0.5, 0.02);
    EXPECT_FALSE(decoder.finished());
}

TEST_F(DecoderSeekTests, SeekToMiddleInexact) {
    createAudio("chapter.wav", 2.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.seekTo(0.5, /*exact=*/false);

    // При inexact-поиске позиция примерно равна целевой (попали в ближайший кадр).
    EXPECT_NEAR(decoder.getPosition(), 0.5, 0.10);
    EXPECT_FALSE(decoder.finished());
}

TEST_F(DecoderSeekTests, DecodeAfterExactSeek) {
    createAudio("chapter.wav", 2.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.seekTo(0.5, true);

    auto samples = decoder.decodeNext(0.2);

    // 0.2 c * 16000 = 3200, кадры в pending_ уже выровнены по target.
    EXPECT_NEAR(static_cast<double>(samples.size()), 3200.0, 100.0);
    EXPECT_NEAR(decoder.getPosition(), 0.7, 0.03);
    EXPECT_FALSE(decoder.finished());
}

// ------------------------------------------------------------
// seekTo: клампы и границы
// ------------------------------------------------------------

TEST_F(DecoderSeekTests, SeekToZero) {
    createAudio("chapter.wav", 2.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.decodeNext(0.5);
    decoder.seekTo(0.0, true);

    EXPECT_DOUBLE_EQ(decoder.getPosition(), 0.0);
    EXPECT_FALSE(decoder.finished());
}

TEST_F(DecoderSeekTests, SeekToEndMarksFinished) {
    createAudio("chapter.wav", 2.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    const double total = decoder.totalTime();
    decoder.seekTo(total, true);

    EXPECT_TRUE(decoder.finished());
    EXPECT_NEAR(decoder.getPosition(), total, 0.001);
}

TEST_F(DecoderSeekTests, SeekBeyondEndClampsToEndAndFinishes) {
    createAudio("chapter.wav", 2.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.seekTo(999.0, true);

    EXPECT_TRUE(decoder.finished());
    EXPECT_NEAR(decoder.getPosition(), decoder.totalTime(), 0.001);
}

TEST_F(DecoderSeekTests, SeekToNegativeClampsToZero) {
    createAudio("chapter.wav", 2.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.decodeNext(0.5);
    decoder.seekTo(-5.0, true);

    EXPECT_DOUBLE_EQ(decoder.getPosition(), 0.0);
    EXPECT_FALSE(decoder.finished());
}

TEST_F(DecoderSeekTests, SeekToNaNThrows) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    const double nan = std::numeric_limits<double>::quiet_NaN();

    EXPECT_THROW(decoder.seekTo(nan, true), std::runtime_error);
    EXPECT_DOUBLE_EQ(decoder.getPosition(), 0.0);
}

TEST_F(DecoderSeekTests, SeekToInfinityThrows) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    const double inf = std::numeric_limits<double>::infinity();

    EXPECT_THROW(decoder.seekTo(inf, true), std::runtime_error);
    EXPECT_THROW(decoder.seekTo(-inf, true), std::runtime_error);
    EXPECT_DOUBLE_EQ(decoder.getPosition(), 0.0);
}

TEST_F(DecoderSeekTests, SeekAfterFinishUnfinishes) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.seekTo(decoder.totalTime(), true);
    ASSERT_TRUE(decoder.finished());

    decoder.seekTo(0.5, true);
    EXPECT_FALSE(decoder.finished());
    EXPECT_NEAR(decoder.getPosition(), 0.5, 0.02);
}

// ------------------------------------------------------------
// jump_forward / jump_back
// ------------------------------------------------------------

TEST_F(DecoderSeekTests, JumpForwardFromStart) {
    createAudio("chapter.wav", 2.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.jump_forward(0.5, true);

    EXPECT_NEAR(decoder.getPosition(), 0.5, 0.02);
    EXPECT_FALSE(decoder.finished());
}

TEST_F(DecoderSeekTests, JumpForwardFromMiddle) {
    createAudio("chapter.wav", 2.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.seekTo(0.5, true);
    decoder.jump_forward(0.3, true);

    EXPECT_NEAR(decoder.getPosition(), 0.8, 0.03);
}

TEST_F(DecoderSeekTests, JumpBackFromMiddle) {
    createAudio("chapter.wav", 2.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.seekTo(1.0, true);
    decoder.jump_back(0.4, true);

    EXPECT_NEAR(decoder.getPosition(), 0.6, 0.03);
}

TEST_F(DecoderSeekTests, JumpBackPastZeroClamps) {
    createAudio("chapter.wav", 2.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.seekTo(0.5, true);
    decoder.jump_back(10.0, true);

    EXPECT_DOUBLE_EQ(decoder.getPosition(), 0.0);
    EXPECT_FALSE(decoder.finished());
}

TEST_F(DecoderSeekTests, JumpForwardPastEndFinishes) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.jump_forward(10.0, true);

    EXPECT_TRUE(decoder.finished());
    EXPECT_NEAR(decoder.getPosition(), decoder.totalTime(), 0.01);
}

TEST_F(DecoderSeekTests, JumpZeroIsNoOp) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.seekTo(0.5, true);
    decoder.jump_forward(0.0, true);
    EXPECT_NEAR(decoder.getPosition(), 0.5, 0.02);

    decoder.jump_back(0.0, true);
    EXPECT_NEAR(decoder.getPosition(), 0.5, 0.02);
}

// ------------------------------------------------------------
// reset()
// ------------------------------------------------------------

TEST_F(DecoderSeekTests, ResetFromMiddle) {
    createAudio("chapter.wav", 2.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.decodeNext(1.0);
    decoder.reset();

    EXPECT_DOUBLE_EQ(decoder.getPosition(), 0.0);
    EXPECT_FALSE(decoder.finished());
}

TEST_F(DecoderSeekTests, ResetAfterFinish) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.decodeNext(10.0);
    ASSERT_TRUE(decoder.finished());

    decoder.reset();
    EXPECT_FALSE(decoder.finished());
    EXPECT_DOUBLE_EQ(decoder.getPosition(), 0.0);
}

TEST_F(DecoderSeekTests, ResetThenDecodeAgainWorks) {
    createAudio("chapter.wav", 2.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.decodeNext(1.0);
    decoder.reset();

    auto samples = decoder.decodeNext(0.5);
    EXPECT_NEAR(static_cast<double>(samples.size()), 8000.0, 100.0);
    EXPECT_NEAR(decoder.getPosition(), 0.5, 0.02);
}
