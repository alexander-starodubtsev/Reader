#include "Audio/fixtures/AudioTestFixture.hpp"
#include "reader/Audio/Decoder.hpp"

#include <gtest/gtest.h>

#include <cmath>

// Внимание: подразумевается, что AudioFilesBase сортирует файлы
// лексикографически, поэтому chapter1.wav идёт первым.
class DecoderMultiFileTests : public AudioTestFixture {};

// ------------------------------------------------------------
// totalTime
// ------------------------------------------------------------

TEST_F(DecoderMultiFileTests, TotalTimeIsSumOfFiles) {
    createAudio("chapter1.wav", 1.0);
    createAudio("chapter2.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    EXPECT_NEAR(decoder.totalTime(), 2.0, 0.05);
}

TEST_F(DecoderMultiFileTests, TotalTimeThreeFiles) {
    createAudio("a.wav", 1.0);
    createAudio("b.wav", 2.0);
    createAudio("c.wav", 0.5);
    prepareBook();

    Decoder decoder(*audioFiles);
    EXPECT_NEAR(decoder.totalTime(), 3.5, 0.10);
}

// ------------------------------------------------------------
// Декодирование сквозь границу файлов
// ------------------------------------------------------------

TEST_F(DecoderMultiFileTests, DecodeAcrossFileBoundary) {
    createAudio("chapter1.wav", 1.0);
    createAudio("chapter2.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    auto samples = decoder.decodeNext(1.5);

    EXPECT_NEAR(static_cast<double>(samples.size()) / 16000.0, 1.5, 0.05);
    EXPECT_NEAR(decoder.getPosition(), 1.5, 0.05);
    EXPECT_FALSE(decoder.finished());
}

TEST_F(DecoderMultiFileTests, DecodeAllFilesFinishes) {
    createAudio("chapter1.wav", 1.0);
    createAudio("chapter2.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    auto samples = decoder.decodeNext(10.0);

    EXPECT_NEAR(static_cast<double>(samples.size()) / 16000.0, 2.0, 0.10);
    EXPECT_NEAR(decoder.getPosition(), 2.0, 0.05);
    EXPECT_TRUE(decoder.finished());
}

TEST_F(DecoderMultiFileTests, DecodeChunksAcrossFiles) {
    createAudio("chapter1.wav", 1.0);
    createAudio("chapter2.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);

    std::vector<float> all;
    while (!decoder.finished()) {
        auto s = decoder.decodeNext(0.25);
        all.insert(all.end(), s.begin(), s.end());
        if (s.empty())
            break;
    }

    EXPECT_NEAR(static_cast<double>(all.size()) / 16000.0, 2.0, 0.10);
    EXPECT_TRUE(decoder.finished());
}

// ------------------------------------------------------------
// currentFilePos
// ------------------------------------------------------------

TEST_F(DecoderMultiFileTests, CurrentFilePosBeforeDecode) {
    createAudio("chapter1.wav", 1.0);
    createAudio("chapter2.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    auto [idx, pos] = decoder.currentFilePos();

    EXPECT_EQ(idx, -1);
    EXPECT_DOUBLE_EQ(pos, 0.0);
}

TEST_F(DecoderMultiFileTests, CurrentFilePosInFirstFile) {
    createAudio("chapter1.wav", 1.0);
    createAudio("chapter2.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.decodeNext(0.5);

    auto [idx, pos] = decoder.currentFilePos();
    EXPECT_EQ(idx, 0);
    EXPECT_NEAR(pos, 0.5, 0.03);
}

TEST_F(DecoderMultiFileTests, CurrentFilePosInSecondFile) {
    createAudio("chapter1.wav", 1.0);
    createAudio("chapter2.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.decodeNext(1.3);

    auto [idx, pos] = decoder.currentFilePos();
    EXPECT_EQ(idx, 1);
    EXPECT_NEAR(pos, 0.3, 0.08);
}

// ------------------------------------------------------------
// seek / jump в мультифайловой книге
// ------------------------------------------------------------

TEST_F(DecoderMultiFileTests, SeekToSecondFile) {
    createAudio("chapter1.wav", 1.0);
    createAudio("chapter2.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.seekTo(1.5, true);

    EXPECT_NEAR(decoder.getPosition(), 1.5, 0.05);
    EXPECT_FALSE(decoder.finished());

    auto [idx, pos] = decoder.currentFilePos();
    EXPECT_EQ(idx, 1);
    EXPECT_NEAR(pos, 0.5, 0.05);
}

TEST_F(DecoderMultiFileTests, JumpForwardAcrossFiles) {
    createAudio("chapter1.wav", 1.0);
    createAudio("chapter2.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.jump_forward(1.5, true);

    EXPECT_NEAR(decoder.getPosition(), 1.5, 0.05);
    auto [idx, _] = decoder.currentFilePos();
    EXPECT_EQ(idx, 1);
}

TEST_F(DecoderMultiFileTests, JumpBackAcrossFiles) {
    createAudio("chapter1.wav", 1.0);
    createAudio("chapter2.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.seekTo(1.5, true);
    decoder.jump_back(0.8, true);

    EXPECT_NEAR(decoder.getPosition(), 0.7, 0.05);
    auto [idx, _] = decoder.currentFilePos();
    EXPECT_EQ(idx, 0);
}

TEST_F(DecoderMultiFileTests, ResetReturnsToFirstFile) {
    createAudio("chapter1.wav", 1.0);
    createAudio("chapter2.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);
    decoder.decodeNext(1.5);
    decoder.reset();

    EXPECT_DOUBLE_EQ(decoder.getPosition(), 0.0);
    auto [idx, pos] = decoder.currentFilePos();
    EXPECT_EQ(idx, 0);
    EXPECT_NEAR(pos, 0.0, 0.02);
}
