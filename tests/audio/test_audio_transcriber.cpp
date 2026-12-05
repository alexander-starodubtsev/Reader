#include "AudioFixtures.hpp"
#include "reader/audio/AudioTranscriber.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

#ifndef WHISPER_MODEL_PATH
#define WHISPER_MODEL_PATH ""
#endif

namespace fs = std::filesystem;

// ===========================================================================
//  CONSTRUCTOR / error paths (не требуют загрузки модели)
// ===========================================================================

TEST(AudioTranscriberConstruction, ThrowsOnNonExistentModelPath) {
    EXPECT_THROW(AudioTranscriber("/nonexistent/model.bin"), std::runtime_error);
}

TEST(AudioTranscriberConstruction, ThrowsOnEmptyPath) {
    EXPECT_THROW(AudioTranscriber(""), std::runtime_error);
}

TEST(AudioTranscriberConstruction, ThrowsOnDirectoryPath) {
    reader::test::TempDirectory tmp;
    EXPECT_THROW(AudioTranscriber(tmp.path().string()), std::runtime_error);
}

// ===========================================================================
//  ИНТЕГРАЦИЯ — реальная модель (опционально)
// ===========================================================================

class AudioTranscriberIntegration : public ::testing::Test {
  protected:
    void SetUp() override {
        if (!fs::exists(WHISPER_MODEL_PATH) || std::string(WHISPER_MODEL_PATH).empty()) {
            GTEST_SKIP() << "Whisper model not available at " << WHISPER_MODEL_PATH;
        }
    }
};

TEST_F(AudioTranscriberIntegration, EmptySamplesReturnsEmptyString) {
    AudioTranscriber t(WHISPER_MODEL_PATH);
    EXPECT_EQ(t.transcribeSamples({}), "");
}

TEST_F(AudioTranscriberIntegration, SilenceProducesString) {
    AudioTranscriber t(WHISPER_MODEL_PATH);
    std::vector<float> silence(16000, 0.0f); // 1 сек тишины
    EXPECT_NO_THROW({
        auto text = t.transcribeSamples(silence);
        // Может быть пустая строка или галлюцинация — не проверяем содержимое,
        // проверяем только что не упало.
        (void)text;
    });
}

TEST_F(AudioTranscriberIntegration, ShortSineDoesNotThrow) {
    AudioTranscriber t(WHISPER_MODEL_PATH);
    std::vector<float> sine(16000);
    for (int i = 0; i < 16000; ++i) {
        sine[i] = 0.1f * std::sin(2.0f * 3.14159f * 440.0f * i / 16000.0f);
    }
    EXPECT_NO_THROW(t.transcribeSamples(sine));
}
