#pragma once

#include <string>
#include <filesystem>
#include <vector>
#include <cstdint>
#include "reader/audio/AudioTranscriber.hpp"
#include "reader/audio/AudioLibraryDatabase.hpp"

class AudioSource {
public:
    AudioSource(
        const std::string& directoryPath,
        AudioTranscriber& transcriber,
        AudioLibraryDatabase& database
    );

    ~AudioSource() = default;

    // Non-copyable
    AudioSource(const AudioSource&) = delete;
    AudioSource& operator=(const AudioSource&) = delete;

    double duration() const noexcept;
    int64_t durationSamples() const noexcept;
    size_t fileCount() const noexcept;

    // Transcribe a specific time range [startSeconds, startSeconds + durationSeconds]
    std::string transcribe(double startSeconds, double durationSeconds);

private:
    std::filesystem::path directoryPath_;
    AudioTranscriber& transcriber_;
    AudioLibraryDatabase& database_;

    int64_t bookId_;
    int64_t totalDurationSamples_;
    std::vector<AudioFileRecord> cachedFiles_;

    void synchronizeFiles();
    int64_t getFileDurationInSamples(const std::filesystem::path& filePath);

    // High-performance direct memory audio extraction (avoids writing temp files to disk)
    std::vector<float> extractAudioSegmentDirect(const std::string& filePath, int64_t localStartSample, int64_t localDurationSamples);
};
