#include "Audio/fixtures/AudioTestFixture.hpp"
#include "reader/Audio/Decoder.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <stdexcept>

class DecoderConstructorTests : public AudioTestFixture {};
class DecoderEdgeCaseTests : public AudioTestFixture {};

// ------------------------------------------------------------
// Валидация AudioTarget в конструкторе
// ------------------------------------------------------------

TEST_F(DecoderConstructorTests, RejectsZeroSampleRate) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    AudioTarget target{};
    target.sampleRate = 0;
    target.channels = 1;
    target.format = AudioTarget::SampleFormat::F32;

    EXPECT_THROW({ Decoder d(*audioFiles, target); }, std::runtime_error);
}

TEST_F(DecoderConstructorTests, RejectsNegativeSampleRate) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    AudioTarget target{};
    target.sampleRate = -16000;
    target.channels = 1;
    target.format = AudioTarget::SampleFormat::F32;

    EXPECT_THROW({ Decoder d(*audioFiles, target); }, std::runtime_error);
}

TEST_F(DecoderConstructorTests, RejectsZeroChannels) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    AudioTarget target{};
    target.sampleRate = 16000;
    target.channels = 0;
    target.format = AudioTarget::SampleFormat::F32;

    EXPECT_THROW({ Decoder d(*audioFiles, target); }, std::runtime_error);
}

TEST_F(DecoderConstructorTests, RejectsNegativeChannels) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    AudioTarget target{};
    target.sampleRate = 16000;
    target.channels = -2;
    target.format = AudioTarget::SampleFormat::F32;

    EXPECT_THROW({ Decoder d(*audioFiles, target); }, std::runtime_error);
}

// ------------------------------------------------------------
// Очень маленькие/специфичные duration
// ------------------------------------------------------------

TEST_F(DecoderEdgeCaseTests, TinyDurationProducesZeroSamples) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    // 1e-9 * 16000 = 1.6e-5 -> static_cast<size_t> = 0
    auto samples = decoder.decodeNext(1e-9);

    EXPECT_TRUE(samples.empty());
    EXPECT_DOUBLE_EQ(decoder.getPosition(), 0.0);
    EXPECT_FALSE(decoder.finished());
}

TEST_F(DecoderEdgeCaseTests, SampleWorthOfTimeProducesOneSample) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    // 1/16000 секунды = ровно 1 сэмпл
    auto samples = decoder.decodeNext(1.0 / 16000.0);

    EXPECT_EQ(samples.size(), 1u);
    EXPECT_NEAR(decoder.getPosition(), 1.0 / 16000.0, 1e-6);
}

// ------------------------------------------------------------
// currentFilePos до начала работы
// ------------------------------------------------------------

TEST_F(DecoderEdgeCaseTests, CurrentFilePosBeforeDecodeIsSentinel) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    auto [idx, pos] = decoder.currentFilePos();

    EXPECT_EQ(idx, -1);
    EXPECT_DOUBLE_EQ(pos, 0.0);
}

// ------------------------------------------------------------
// Источник с другим sample rate / числом каналов
// ------------------------------------------------------------

TEST_F(DecoderEdgeCaseTests, SourceAt48kHz) {
    createAudio("chapter.wav", 1.0, /*sampleRate=*/48000, /*channels=*/1);
    prepareBook();

    Decoder decoder(*audioFiles);
    auto samples = decoder.decodeNext(0.5);

    EXPECT_NEAR(static_cast<double>(samples.size()) / 16000.0, 0.5, 0.02);
    EXPECT_NEAR(decoder.getPosition(), 0.5, 0.02);
}

TEST_F(DecoderEdgeCaseTests, StereoSourceIsDownmixed) {
    createAudio("chapter.wav", 1.0, /*sampleRate=*/44100, /*channels=*/2);
    prepareBook();

    Decoder decoder(*audioFiles);
    auto samples = decoder.decodeNext(0.5);

    EXPECT_NEAR(static_cast<double>(samples.size()) / 16000.0, 0.5, 0.02);
    for (float s : samples) {
        EXPECT_TRUE(std::isfinite(s));
    }
}

// ------------------------------------------------------------
// Многократный decode: суммарно совпадает с одним запросом
// ------------------------------------------------------------

TEST_F(DecoderEdgeCaseTests, ManySmallChunksSumToTotal) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);

    size_t total = 0;
    for (int i = 0; i < 100; ++i) {
        auto s = decoder.decodeNext(0.01);
        total += s.size();
        if (decoder.finished())
            break;
    }

    EXPECT_NEAR(static_cast<double>(total) / 16000.0, 1.0, 0.02);
    EXPECT_TRUE(decoder.finished());
}

// ------------------------------------------------------------
// finished() после исчерпания файла
// ------------------------------------------------------------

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

// ------------------------------------------------------------
// Move-семантика
// ------------------------------------------------------------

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

// ------------------------------------------------------------
// Все сэмплы — конечные float в диапазоне [-1; 1]
// ------------------------------------------------------------

TEST_F(DecoderEdgeCaseTests, SamplesAreAllFiniteAndInRange) {
    createAudio("chapter.wav", 1.0, 48000, 2);
    prepareBook();

    Decoder decoder(*audioFiles);

    std::vector<float> all;
    while (!decoder.finished()) {
        auto s = decoder.decodeNext(0.1);
        if (s.empty())
            break;
        all.insert(all.end(), s.begin(), s.end());
    }

    ASSERT_FALSE(all.empty());
    for (float s : all) {
        EXPECT_TRUE(std::isfinite(s));
        EXPECT_GE(s, -1.0f);
        EXPECT_LE(s, 1.0f);
    }
}
