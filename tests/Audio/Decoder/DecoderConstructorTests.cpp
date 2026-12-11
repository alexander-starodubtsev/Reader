#include "Audio/fixtures/AudioTestFixture.hpp"
#include "reader/Audio/Decoder.hpp"

#include <gtest/gtest.h>

#include <stdexcept>

// Assumes AudioTarget::whisper() returns a mutable AudioTarget by value.
// Adjust the helper if the AudioTarget API differs (e.g. different field
// names, or no mutability).
namespace {

AudioTarget withSampleRate(int rate) {
    AudioTarget t = AudioTarget::whisper();
    t.sampleRate = rate;
    return t;
}

AudioTarget withChannels(int channels) {
    AudioTarget t = AudioTarget::whisper();
    t.channels = channels;
    return t;
}

} // namespace

class DecoderConstructorTests : public AudioTestFixture {};

TEST_F(DecoderConstructorTests, RejectsZeroSampleRate) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    EXPECT_THROW({ Decoder d(*audioFiles, withSampleRate(0)); }, std::runtime_error);
}

TEST_F(DecoderConstructorTests, RejectsNegativeSampleRate) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    EXPECT_THROW({ Decoder d(*audioFiles, withSampleRate(-16000)); }, std::runtime_error);
}

TEST_F(DecoderConstructorTests, RejectsZeroChannels) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    EXPECT_THROW({ Decoder d(*audioFiles, withChannels(0)); }, std::runtime_error);
}

TEST_F(DecoderConstructorTests, RejectsNegativeChannels) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    EXPECT_THROW({ Decoder d(*audioFiles, withChannels(-2)); }, std::runtime_error);
}

TEST_F(DecoderConstructorTests, DefaultTargetIsWhisperProfile) {
    // Sanity check that the default-constructed decoder uses the 16 kHz
    // mono profile documented for the transcription pipeline.
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    auto samples = decoder.decodeNext(1.0);

    EXPECT_EQ(samples.size(), 16000U);
}
