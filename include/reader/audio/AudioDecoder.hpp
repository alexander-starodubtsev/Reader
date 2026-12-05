#pragma once

#include "reader/audio/AudioLibraryDatabase.hpp"
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

class AudioDecoder {
  public:
    AudioDecoder(const std::string& directoryPath, AudioLibraryDatabase& database);
    ~AudioDecoder() = default;

    AudioDecoder(const AudioDecoder&) = delete;
    AudioDecoder& operator=(const AudioDecoder&) = delete;

    void prepare();
    bool decodeNext();
    void decodeAll();

    int64_t bookId() const noexcept { return bookId_; }
    size_t totalFiles() const noexcept { return files_.size(); }
    size_t decodedFilesCount() const noexcept { return nextFileIndex_; }
    int64_t decodedSamples() const noexcept { return decodedSamples_; }
    double decodedSeconds() const noexcept;
    bool isComplete() const noexcept { return nextFileIndex_ >= files_.size(); }

  private:
    std::filesystem::path directoryPath_;
    AudioLibraryDatabase& database_;

    int64_t bookId_ = -1;
    std::vector<AudioFileRecord> files_;
    size_t nextFileIndex_ = 0;
    int64_t decodedSamples_ = 0;
};
