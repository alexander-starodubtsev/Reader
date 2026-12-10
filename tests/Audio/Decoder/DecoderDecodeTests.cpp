#include "Audio/fixtures/AudioTestFixture.hpp"
#include "reader/Audio/Decoder.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <stdexcept>
#include <vector>

class DecoderDecodeTests : public AudioTestFixture {};

// ------------------------------------------------------------
// Нулевое время
// ------------------------------------------------------------

TEST_F(DecoderDecodeTests, DecodeZeroSecondsReturnsEmptyVector) {
    createAudio("chapter.wav", 2.0);
    prepareBook();

    Decoder decoder(*audioFiles);

    auto samples = decoder.decodeNext(0.0);

    EXPECT_TRUE(samples.empty());
    EXPECT_DOUBLE_EQ(decoder.getPosition(), 0.0);
    EXPECT_FALSE(decoder.finished());
}

// ------------------------------------------------------------
// Очень маленькая длительность
// ------------------------------------------------------------

TEST_F(DecoderDecodeTests, DecodeVerySmallDuration) {
    createAudio("chapter.wav", 2.0);
    prepareBook();

    Decoder decoder(*audioFiles);

    auto samples = decoder.decodeNext(0.001);

    EXPECT_EQ(samples.size(), 16);
    EXPECT_NEAR(decoder.getPosition(), 0.001, 0.00001);
    EXPECT_FALSE(decoder.finished());
}

// ------------------------------------------------------------
// Декодирование ровно до конца файла
// ------------------------------------------------------------

TEST_F(DecoderDecodeTests, DecodeExactDuration) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);

    auto samples = decoder.decodeNext(1.0);

    EXPECT_NEAR(static_cast<double>(samples.size()) / 16000.0, 1.0, 0.02);

    EXPECT_NEAR(decoder.getPosition(), 1.0, 0.001);
}

// ------------------------------------------------------------
// Запрос больше длительности файла
// ------------------------------------------------------------

TEST_F(DecoderDecodeTests, DecodeMoreThanAvailable) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);

    auto samples = decoder.decodeNext(10.0);

    EXPECT_NEAR(static_cast<double>(samples.size()) / 16000.0, 1.0, 0.02);

    EXPECT_NEAR(decoder.getPosition(), 1.0, 0.001);
    EXPECT_TRUE(decoder.finished());
}

// ------------------------------------------------------------
// Несколько последовательных вызовов
// ------------------------------------------------------------

TEST_F(DecoderDecodeTests, DecodeMultipleChunks) {
    createAudio("chapter.wav", 3.0);
    prepareBook();

    Decoder decoder(*audioFiles);

    auto first = decoder.decodeNext(1.0);
    auto second = decoder.decodeNext(1.0);
    auto third = decoder.decodeNext(1.0);

    EXPECT_EQ(first.size(), 16000);
    EXPECT_EQ(second.size(), 16000);
    EXPECT_EQ(third.size(), 16000);

    EXPECT_NEAR(decoder.getPosition(), 3.0, 0.001);
}

// ------------------------------------------------------------
// Декодирование после достижения конца
// ------------------------------------------------------------

TEST_F(DecoderDecodeTests, DecodeAfterEndReturnsEmptyVector) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);

    auto first = decoder.decodeNext(10.0);

    ASSERT_FALSE(first.empty());
    ASSERT_TRUE(decoder.finished());

    auto second = decoder.decodeNext(1.0);

    EXPECT_TRUE(second.empty());
    EXPECT_NEAR(decoder.getPosition(), 1.0, 0.001);
    EXPECT_TRUE(decoder.finished());
}

// ------------------------------------------------------------
// Отрицательная длительность
// ------------------------------------------------------------

TEST_F(DecoderDecodeTests, DecodeNegativeDurationThrows) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);

    EXPECT_THROW(decoder.decodeNext(-1.0), std::runtime_error);

    EXPECT_DOUBLE_EQ(decoder.getPosition(), 0.0);
    EXPECT_FALSE(decoder.finished());
}

// ------------------------------------------------------------
// NaN
// ------------------------------------------------------------

TEST_F(DecoderDecodeTests, DecodeNaNDurationThrows) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);

    const double nan = std::numeric_limits<double>::quiet_NaN();

    EXPECT_THROW(decoder.decodeNext(nan), std::runtime_error);
}

// ------------------------------------------------------------
// Положительная бесконечность
// ------------------------------------------------------------

TEST_F(DecoderDecodeTests, DecodePositiveInfinityThrows) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);

    const double inf = std::numeric_limits<double>::infinity();

    EXPECT_THROW(decoder.decodeNext(inf), std::runtime_error);
}

// ------------------------------------------------------------
// Отрицательная бесконечность
// ------------------------------------------------------------

TEST_F(DecoderDecodeTests, DecodeNegativeInfinityThrows) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);

    const double inf = -std::numeric_limits<double>::infinity();

    EXPECT_THROW(decoder.decodeNext(inf), std::runtime_error);
}

// ------------------------------------------------------------
// Проверка корректности значений сэмплов
// ------------------------------------------------------------

TEST_F(DecoderDecodeTests, DecodeProducesFiniteSamples) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);

    auto samples = decoder.decodeNext(0.5);

    ASSERT_FALSE(samples.empty());

    for (float sample : samples) {
        EXPECT_TRUE(std::isfinite(sample));
        EXPECT_GE(sample, -1.0f);
        EXPECT_LE(sample, 1.0f);
    }
}

// ------------------------------------------------------------
// Проверка, что декодирование не возвращает больше запрошенного
// ------------------------------------------------------------

TEST_F(DecoderDecodeTests, DecodeDoesNotReturnMoreSamplesThanRequested) {
    createAudio("chapter.wav", 2.0);
    prepareBook();

    Decoder decoder(*audioFiles);

    auto samples = decoder.decodeNext(0.25);

    EXPECT_EQ(samples.size(), 4000);
}

// ------------------------------------------------------------
// Повторное декодирование с нулевой длительностью
// ------------------------------------------------------------

TEST_F(DecoderDecodeTests, DecodeZeroSecondsDoesNotChangePosition) {
    createAudio("chapter.wav", 2.0);
    prepareBook();

    Decoder decoder(*audioFiles);

    decoder.decodeNext(0.5);

    double positionBefore = decoder.getPosition();

    auto samples = decoder.decodeNext(0.0);

    EXPECT_TRUE(samples.empty());
    EXPECT_DOUBLE_EQ(decoder.getPosition(), positionBefore);
}
