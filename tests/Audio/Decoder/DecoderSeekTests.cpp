#include "Audio/fixtures/AudioTestFixture.hpp"
#include "reader/Audio/Decoder.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <stdexcept>

class DecoderSeekTests : public AudioTestFixture {};

// ---------------------------------------------------------------
// seekTo: basic behavior
// ---------------------------------------------------------------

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

    // Inexact seek snaps to the nearest key frame; allow a wider tolerance.
    EXPECT_NEAR(decoder.getPosition(), 0.5, 0.10);
    EXPECT_FALSE(decoder.finished());
}

TEST_F(DecoderSeekTests, DecodeAfterExactSeek) {
    createAudio("chapter.wav", 2.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.seekTo(0.5, true);

    auto samples = decoder.decodeNext(0.2);

    // 0.2 s * 16000 samples/s. Allow some slack for frame-boundary effects.
    EXPECT_NEAR(static_cast<double>(samples.size()), 3200.0, 100.0);
    EXPECT_NEAR(decoder.getPosition(), 0.7, 0.03);
    EXPECT_FALSE(decoder.finished());
}

// ---------------------------------------------------------------
// seekTo: boundary clamping
// ---------------------------------------------------------------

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

TEST_F(DecoderSeekTests, SeekAfterFinishUnsetsFinished) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.seekTo(decoder.totalTime(), true);
    ASSERT_TRUE(decoder.finished());

    decoder.seekTo(0.5, true);
    EXPECT_FALSE(decoder.finished());
    EXPECT_NEAR(decoder.getPosition(), 0.5, 0.02);
}

TEST_F(DecoderSeekTests, SeekOnFreshDecoderWorks) {
    // No decode has happened yet: fmt == nullptr, currentFileIdx == -1.
    // The seek path must still be able to open the file and locate the target.
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.seekTo(0.5, true);

    EXPECT_NEAR(decoder.getPosition(), 0.5, 0.02);
    EXPECT_FALSE(decoder.finished());
}

TEST_F(DecoderSeekTests, MultipleConsecutiveSeeksAreConsistent) {
    createAudio("chapter.wav", 2.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.seekTo(0.5, true);
    decoder.seekTo(1.5, true);
    decoder.seekTo(0.2, true);

    EXPECT_NEAR(decoder.getPosition(), 0.2, 0.03);

    auto samples = decoder.decodeNext(0.1);
    EXPECT_NEAR(decoder.getPosition(), 0.3, 0.03);
    EXPECT_FALSE(samples.empty());
}

// ---------------------------------------------------------------
// jump_forward / jump_back
// ---------------------------------------------------------------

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

TEST_F(DecoderSeekTests, JumpBackFromStartClampsToZero) {
    createAudio("chapter.wav", 2.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.jump_back(5.0, true);

    EXPECT_DOUBLE_EQ(decoder.getPosition(), 0.0);
    EXPECT_FALSE(decoder.finished());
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

TEST_F(DecoderSeekTests, JumpZeroExactIsNoOp) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.seekTo(0.5, true);
    decoder.jump_forward(0.0, true);

    EXPECT_NEAR(decoder.getPosition(), 0.5, 0.02);
}

// ---------------------------------------------------------------
// reset
// ---------------------------------------------------------------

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

TEST_F(DecoderSeekTests, NegativeJumpForwardBehavesAsJumpBack) {
    // jump_forward(-x) delegates to seek(absPos - x), same as jump_back(x).
    createAudio("chapter.wav", 2.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.seekTo(1.0, true);
    decoder.jump_forward(-0.3, true);

    EXPECT_NEAR(decoder.getPosition(), 0.7, 0.03);
}

TEST_F(DecoderSeekTests, NegativeJumpBackBehavesAsJumpForward) {
    createAudio("chapter.wav", 2.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.seekTo(1.0, true);
    decoder.jump_back(-0.3, true);

    EXPECT_NEAR(decoder.getPosition(), 1.3, 0.03);
}

TEST_F(DecoderSeekTests, InexactThenExactSeekMatchesPureExact) {
    createAudio("chapter.wav", 2.0);
    prepareBook();

    Decoder a(*audioFiles);
    Decoder b(*audioFiles);

    a.seekTo(0.5, /*exact=*/false);
    a.seekTo(0.8, /*exact=*/true);
    b.seekTo(0.8, /*exact=*/true);

    auto sa = a.decodeNext(0.2);
    auto sb = b.decodeNext(0.2);

    ASSERT_EQ(sa.size(), sb.size());
    for (std::size_t i = 0; i < sa.size(); ++i) {
        EXPECT_FLOAT_EQ(sa[i], sb[i]) << "at index " << i;
    }
}

TEST_F(DecoderSeekTests, NegativeJumpForwardBehavesAsJumpBack) {
    // jump_forward(-x) and jump_back(x) are documented to be equivalent;
    // this pins that down before it can silently drift.
    createAudio("chapter.wav", 2.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.seekTo(1.0, true);
    decoder.jump_forward(-0.3, true);

    EXPECT_NEAR(decoder.getPosition(), 0.7, 0.03);
}

TEST_F(DecoderSeekTests, NegativeJumpBackBehavesAsJumpForward) {
    createAudio("chapter.wav", 2.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.seekTo(1.0, true);
    decoder.jump_back(-0.3, true);

    EXPECT_NEAR(decoder.getPosition(), 1.3, 0.03);
}

TEST_F(DecoderSeekTests, InexactThenExactSeekMatchesPureExact) {
    // An exact seek that follows an inexact one must produce the same
    // samples as a fresh decoder seeking straight to the same point. This
    // catches state left behind in pending_ or swr by the inexact path.
    createAudio("chapter.wav", 2.0);
    prepareBook();

    Decoder a(*audioFiles);
    Decoder b(*audioFiles);

    a.seekTo(0.5, /*exact=*/false);
    a.seekTo(0.8, /*exact=*/true);
    b.seekTo(0.8, /*exact=*/true);

    auto sa = a.decodeNext(0.2);
    auto sb = b.decodeNext(0.2);

    ASSERT_EQ(sa.size(), sb.size());
    for (std::size_t i = 0; i < sa.size(); ++i) {
        EXPECT_FLOAT_EQ(sa[i], sb[i]) << "at index " << i;
    }
}
