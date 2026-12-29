#include "Audio/fixtures/AudioTestFixture.hpp"
#include "reader/Audio/Decoder.hpp"

#include <gtest/gtest.h>

#include <cmath>

// Verifies that the internal SwrContext configuration correctly resamples
// from common source rates to the 16 kHz whisper target and downmixes
// multi-channel sources.

class DecoderSampleRateTests : public AudioTestFixture {};

TEST_F(DecoderSampleRateTests, SourceAt8kHzUpsampled) {
    createAudio("chapter.wav", 1.0, /*sampleRate=*/8000, /*channels=*/1);
    prepareBook();

    Decoder decoder(*audioFiles);
    auto samples = decoder.decodeNext(0.5);

    // Upsampling 8k -> 16k, output count matches requested duration.
    EXPECT_NEAR(static_cast<double>(samples.size()) / 16000.0, 0.5, 0.02);
    EXPECT_NEAR(decoder.getPosition(), 0.5, 0.02);
}

TEST_F(DecoderSampleRateTests, SourceAt22kHz) {
    createAudio("chapter.wav", 1.0, /*sampleRate=*/22050, /*channels=*/1);
    prepareBook();

    Decoder decoder(*audioFiles);
    auto samples = decoder.decodeNext(0.5);

    // Non-integer ratio 22050 / 16000; allow slightly more slack.
    EXPECT_NEAR(static_cast<double>(samples.size()) / 16000.0, 0.5, 0.03);
}

TEST_F(DecoderSampleRateTests, SourceAt48kHz) {
    createAudio("chapter.wav", 1.0, /*sampleRate=*/48000, /*channels=*/1);
    prepareBook();

    Decoder decoder(*audioFiles);
    auto samples = decoder.decodeNext(0.5);

    EXPECT_NEAR(static_cast<double>(samples.size()) / 16000.0, 0.5, 0.02);
    EXPECT_NEAR(decoder.getPosition(), 0.5, 0.02);
}

TEST_F(DecoderSampleRateTests, SourceAt96kHz) {
    createAudio("chapter.wav", 1.0, /*sampleRate=*/96000, /*channels=*/1);
    prepareBook();

    Decoder decoder(*audioFiles);
    auto samples = decoder.decodeNext(0.5);

    EXPECT_NEAR(static_cast<double>(samples.size()) / 16000.0, 0.5, 0.02);
    EXPECT_NEAR(decoder.getPosition(), 0.5, 0.02);
}

TEST_F(DecoderSampleRateTests, StereoSourceDownmixedToMono) {
    createAudio("chapter.wav", 1.0, /*sampleRate=*/44100, /*channels=*/2);
    prepareBook();

    Decoder decoder(*audioFiles);
    auto samples = decoder.decodeNext(0.5);

    EXPECT_NEAR(static_cast<double>(samples.size()) / 16000.0, 0.5, 0.02);
    for (float s : samples) {
        EXPECT_TRUE(std::isfinite(s));
    }
}

TEST_F(DecoderSampleRateTests, NoResamplingProducesExactSampleCount) {
    // Source is already 16 kHz mono, which matches the whisper target. The
    // resampler should pass samples through without introducing drift, so
    // the requested half-second should yield exactly 8000 floats.
    createAudio("chapter.wav", 1.0, /*sampleRate=*/16000, /*channels=*/1);
    prepareBook();

    Decoder decoder(*audioFiles);
    auto samples = decoder.decodeNext(0.5);

    EXPECT_EQ(samples.size(), 8000U);
}

TEST_F(DecoderSampleRateTests, StereoWithIdenticalChannelsDownmixes) {
    // When both source channels carry the same signal, a mono downmix
    // through swr is expected to preserve the amplitude approximately
    // (typically via (L + R) / 2, not L + R). This test only asserts
    // plausibility — exact coefficient depends on swr configuration.
    createAudio("chapter.wav", 0.5, 44100, 2);
    prepareBook();

    Decoder decoder(*audioFiles);
    auto samples = decoder.decodeNext(0.5);

    ASSERT_FALSE(samples.empty());
    float peak = 0.0F;
    for (float s : samples) {
        peak = std::max(peak, std::fabs(s));
    }

    // Downmix must not sum the two identical channels (that would clip at
    // ±1.0 across the whole buffer). A modest peak is expected.
    EXPECT_LE(peak, 1.0F);
}
