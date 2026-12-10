#include "Audio/fixtures/AudioTestFixture.hpp"
#include "reader/Audio/Decoder.hpp"

#include <gtest/gtest.h>

class DecoderBasicTests : public AudioTestFixture {};

TEST_F(DecoderBasicTests, ConstructorStartsAtBeginning) {
    createAudio("chapter.wav", 2.0);
    prepareBook();

    Decoder decoder(*audioFiles);

    EXPECT_DOUBLE_EQ(decoder.getPosition(), 0.0);
    EXPECT_NEAR(decoder.totalTime(), 2.0, 0.02);
    EXPECT_FALSE(decoder.finished());
}

TEST_F(DecoderBasicTests, DecodeNextReturnsCorrectNumberOfSamples) {
    createAudio("chapter.wav", 2.0);
    prepareBook();

    Decoder decoder(*audioFiles);

    auto samples = decoder.decodeNext(1.0);

    const size_t expected = 1 * 16000; // AudioTarget::whisper(): 16 kHz, mono

    EXPECT_EQ(samples.size(), expected);
    EXPECT_NEAR(decoder.getPosition(), 1.0, 0.001);
}

TEST_F(DecoderBasicTests, DecodeUntilEnd) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);

    auto samples = decoder.decodeNext(10.0);

    EXPECT_NEAR(static_cast<double>(samples.size()) / 16000.0, 1.0, 0.02);

    EXPECT_TRUE(decoder.finished());
}

TEST_F(DecoderBasicTests, NegativeDurationThrows) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);

    EXPECT_THROW(decoder.decodeNext(-1.0), std::runtime_error);
}
