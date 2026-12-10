#pragma once

#include "reader/Audio/AudioFilesBase.hpp"
#include "Audio/fixtures/AudioGenerator.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <string>
#include <filesystem>
#include <memory>

class AudioTestFixture : public ::testing::Test {
protected:
    std::filesystem::path tempDir;
    std::unique_ptr<AudioFilesBase> audioFiles;

    void SetUp() override {
        tempDir =
            std::filesystem::temp_directory_path() /
            ("reader_test_" + std::to_string(
                std::chrono::steady_clock::now()
                    .time_since_epoch().count()
            ));

        std::filesystem::create_directories(tempDir);
    }

    void TearDown() override {
        audioFiles.reset();

        std::error_code ec;
        std::filesystem::remove_all(tempDir, ec);
    }

    void createAudio(
        const std::string& filename,
        double duration,
        int sampleRate = 44100,
        int channels = 1
    ) {
        AudioTest::generateWav(
            tempDir / filename,
            duration,
            sampleRate,
            channels
        );
    }

    void prepareBook() {
        audioFiles = std::make_unique<AudioFilesBase>(
            tempDir.string()
        );

        audioFiles->prepare();
    }
};
