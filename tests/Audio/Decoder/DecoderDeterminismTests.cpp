#include "Audio/fixtures/AudioTestFixture.hpp"
#include "reader/Audio/Decoder.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <vector>

// The decoder is expected to be deterministic: producing the same samples
// for the same logical position, regardless of how the reads were split
// into chunks. These tests protect against regressions in the pending_
// buffer handling and in the resampler state reset on seek/reset.

class DecoderDeterminismTests : public AudioTestFixture {};

TEST_F(DecoderDeterminismTests, ResetThenDecodeProducesIdenticalSamples) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    auto first = decoder.decodeNext(0.5);

    decoder.reset();
    auto second = decoder.decodeNext(0.5);

    ASSERT_EQ(first.size(), second.size());
    for (std::size_t i = 0; i < first.size(); ++i) {
        EXPECT_FLOAT_EQ(first[i], second[i]) << "at index " << i;
    }
}

TEST_F(DecoderDeterminismTests, ChunkedDecodeMatchesSingleCall) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder chunked(*audioFiles);
    Decoder single(*audioFiles);

    std::vector<float> chunkedSamples;
    for (int i = 0; i < 10; ++i) {
        auto s = chunked.decodeNext(0.05);
        chunkedSamples.insert(chunkedSamples.end(), s.begin(), s.end());
    }
    auto singleSamples = single.decodeNext(0.5);

    ASSERT_EQ(chunkedSamples.size(), singleSamples.size());
    for (std::size_t i = 0; i < chunkedSamples.size(); ++i) {
        EXPECT_FLOAT_EQ(chunkedSamples[i], singleSamples[i]) << "at index " << i;
    }
}

TEST_F(DecoderDeterminismTests, ChunkedDecodeAcrossFilesMatchesSingleCall) {
    createAudio("chapter1.wav", 0.5);
    createAudio("chapter2.wav", 0.5);
    prepareBook();

    Decoder chunked(*audioFiles);
    Decoder single(*audioFiles);

    std::vector<float> chunkedSamples;
    while (!chunked.finished()) {
        auto s = chunked.decodeNext(0.1);
        if (s.empty() && chunked.finished())
            break;
        chunkedSamples.insert(chunkedSamples.end(), s.begin(), s.end());
    }
    auto singleSamples = single.decodeNext(10.0);

    ASSERT_EQ(chunkedSamples.size(), singleSamples.size());
    for (std::size_t i = 0; i < chunkedSamples.size(); ++i) {
        EXPECT_FLOAT_EQ(chunkedSamples[i], singleSamples[i]) << "at index " << i;
    }
}

TEST_F(DecoderDeterminismTests, SeekToSamePositionTwiceIsIdempotent) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder a(*audioFiles);
    Decoder b(*audioFiles);

    a.seekTo(0.4, true);
    b.seekTo(0.4, true);
    b.seekTo(0.4, true);

    auto sa = a.decodeNext(0.2);
    auto sb = b.decodeNext(0.2);

    ASSERT_EQ(sa.size(), sb.size());
    for (std::size_t i = 0; i < sa.size(); ++i) {
        EXPECT_FLOAT_EQ(sa[i], sb[i]) << "at index " << i;
    }
}

TEST_F(DecoderDeterminismTests, TwoDecodersOnSameBookAreIndependent) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder a(*audioFiles);
    Decoder b(*audioFiles);

    a.decodeNext(0.5);
    b.decodeNext(0.3);

    // Interleaved calls on independent decoders must not affect each other.
    auto sa = a.decodeNext(0.2);
    auto sb = b.decodeNext(0.2);

    EXPECT_NEAR(static_cast<double>(sa.size()), 3200.0, 50.0);
    EXPECT_NEAR(static_cast<double>(sb.size()), 3200.0, 50.0);
    EXPECT_NEAR(a.getPosition(), 0.7, 0.02);
    EXPECT_NEAR(b.getPosition(), 0.5, 0.02);
}

TEST_F(DecoderDeterminismTests, TwoDecodersOnSameBookAreIndependent) {
    // The background transcription pass and an on-demand playback buffer
    // both construct their own Decoder over the same AudioFilesBase. Each
    // decoder must own its position and pending state independently.
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder a(*audioFiles);
    Decoder b(*audioFiles);

    a.decodeNext(0.5);
    b.decodeNext(0.3);

    auto sa = a.decodeNext(0.2);
    auto sb = b.decodeNext(0.2);

    EXPECT_NEAR(static_cast<double>(sa.size()), 3200.0, 50.0);
    EXPECT_NEAR(static_cast<double>(sb.size()), 3200.0, 50.0);
    EXPECT_NEAR(a.getPosition(), 0.7, 0.02);
    EXPECT_NEAR(b.getPosition(), 0.5, 0.02);
}
