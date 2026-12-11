#include "Audio/fixtures/AudioTestFixture.hpp"
#include "reader/Audio/Decoder.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

class DecoderEdgeCaseTests : public AudioTestFixture {};

// ---------------------------------------------------------------
// Very small durations
// ---------------------------------------------------------------

TEST_F(DecoderEdgeCaseTests, TinyDurationProducesZeroSamples) {
    // 1e-9 * 16000 = 1.6e-5, which truncates to zero target samples.
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    auto samples = decoder.decodeNext(1e-9);

    EXPECT_TRUE(samples.empty());
    EXPECT_DOUBLE_EQ(decoder.getPosition(), 0.0);
    EXPECT_FALSE(decoder.finished());
}

TEST_F(DecoderEdgeCaseTests, OneSampleWorthOfTime) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    auto samples = decoder.decodeNext(1.0 / 16000.0);

    EXPECT_EQ(samples.size(), 1U);
    EXPECT_NEAR(decoder.getPosition(), 1.0 / 16000.0, 1e-6);
}

TEST_F(DecoderEdgeCaseTests, ZeroDurationAfterFinishKeepsFinished) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.decodeNext(10.0);
    ASSERT_TRUE(decoder.finished());

    auto samples = decoder.decodeNext(0.0);

    EXPECT_TRUE(samples.empty());
    EXPECT_TRUE(decoder.finished());
}

// ---------------------------------------------------------------
// currentFilePos
// ---------------------------------------------------------------

TEST_F(DecoderEdgeCaseTests, CurrentFilePosBeforeDecodeIsSentinel) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    auto [idx, pos] = decoder.currentFilePos();

    EXPECT_EQ(idx, -1);
    EXPECT_DOUBLE_EQ(pos, 0.0);
}

TEST_F(DecoderEdgeCaseTests, CurrentFilePosAfterSeekToEndIsSentinelWhenFresh) {
    // If no file has ever been opened, currentFileIdx remains -1 even after
    // a seek-to-end. This is the documented sentinel for "no file open".
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.seekTo(decoder.totalTime(), true);

    auto [idx, pos] = decoder.currentFilePos();
    EXPECT_EQ(idx, -1);
    EXPECT_DOUBLE_EQ(pos, 0.0);
}

// ---------------------------------------------------------------
// Very short file
// ---------------------------------------------------------------

TEST_F(DecoderEdgeCaseTests, FileShorterThanOneTargetSample) {
    // 0.00005 s at 44.1 kHz is ~2 source samples; after downsampling to
    // 16 kHz this may produce 0 or 1 samples. Either is acceptable, but the
    // decoder must finish cleanly and never exceed the source length.
    createAudio("chapter.wav", 0.00005);
    prepareBook();

    Decoder decoder(*audioFiles);
    auto samples = decoder.decodeNext(1.0);

    EXPECT_LE(samples.size(), 2U);
    EXPECT_TRUE(decoder.finished());
}

// ---------------------------------------------------------------
// Repeated decoding and finish semantics
// ---------------------------------------------------------------

TEST_F(DecoderEdgeCaseTests, FinishedOnlyAfterAllDataConsumed) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    auto first = decoder.decodeNext(0.5);

    EXPECT_FALSE(first.empty());
    EXPECT_FALSE(decoder.finished());

    auto rest = decoder.decodeNext(10.0);
    EXPECT_FALSE(rest.empty());
    EXPECT_TRUE(decoder.finished());
}

TEST_F(DecoderEdgeCaseTests, DecodeAfterFinishKeepsPosition) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.decodeNext(10.0);
    const double posBefore = decoder.getPosition();

    auto samples = decoder.decodeNext(1.0);

    EXPECT_TRUE(samples.empty());
    EXPECT_DOUBLE_EQ(decoder.getPosition(), posBefore);
    EXPECT_TRUE(decoder.finished());
}

TEST_F(DecoderEdgeCaseTests, ManySmallChunksSumToTotal) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);

    std::size_t total = 0;
    for (int i = 0; i < 200; ++i) {
        auto s = decoder.decodeNext(0.01);
        total += s.size();
        if (decoder.finished()) {
            break;
        }
    }

    EXPECT_NEAR(static_cast<double>(total) / 16000.0, 1.0, 0.02);
    EXPECT_TRUE(decoder.finished());
}

// ---------------------------------------------------------------
// Move semantics
// ---------------------------------------------------------------

TEST_F(DecoderEdgeCaseTests, MoveConstructorPreservesState) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder original(*audioFiles);
    original.decodeNext(0.5);

    Decoder moved(std::move(original));

    EXPECT_NEAR(moved.getPosition(), 0.5, 0.02);
    EXPECT_FALSE(moved.finished());
}

TEST_F(DecoderEdgeCaseTests, MoveAssignmentPreservesState) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder a(*audioFiles);
    Decoder b(*audioFiles);

    a.decodeNext(0.5);
    b = std::move(a);

    EXPECT_NEAR(b.getPosition(), 0.5, 0.02);
}

// ---------------------------------------------------------------
// Sample value sanity
// ---------------------------------------------------------------

TEST_F(DecoderEdgeCaseTests, SamplesAreAllFiniteAndInRange) {
    createAudio("chapter.wav", 1.0, 48000, 2);
    prepareBook();

    Decoder decoder(*audioFiles);

    std::vector<float> all;
    while (!decoder.finished()) {
        auto s = decoder.decodeNext(0.1);
        if (s.empty() && decoder.finished()) {
            break;
        }
        all.insert(all.end(), s.begin(), s.end());
    }

    ASSERT_FALSE(all.empty());
    for (float s : all) {
        EXPECT_TRUE(std::isfinite(s));
        EXPECT_GE(s, -1.0F);
        EXPECT_LE(s, 1.0F);
    }
}

TEST_F(DecoderEdgeCaseTests, DurationJustUnderOneSampleRoundsToZero) {
    // A duration that produces fewer than one target sample must yield an
    // empty result and leave the position untouched. Complements the 1e-9
    // case (which is extremely small) with a value right at the rounding
    // boundary of static_cast<size_t>(seconds * 16000).
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    const double justUnderOneSample = (1.0 / 16000.0) * 0.99;
    auto samples = decoder.decodeNext(justUnderOneSample);

    EXPECT_TRUE(samples.empty());
    EXPECT_DOUBLE_EQ(decoder.getPosition(), 0.0);
    EXPECT_FALSE(decoder.finished());
}

TEST_F(DecoderEdgeCaseTests, TotalTimeIsInvariantAcrossOperations) {
    // totalTime() describes the book, not the playhead. No sequence of
    // decode/seek/jump/reset must change it.
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    const double total = decoder.totalTime();
    ASSERT_NEAR(total, 1.0, 0.02);

    auto check = [&]() { EXPECT_DOUBLE_EQ(decoder.totalTime(), total); };

    check();
    decoder.decodeNext(0.5);
    check();
    decoder.seekTo(0.8, true);
    check();
    decoder.jump_back(0.3, true);
    check();
    decoder.jump_forward(10.0, true);
    check();
    decoder.reset();
    check();
}
