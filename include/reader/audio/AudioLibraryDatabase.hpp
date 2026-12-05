#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

struct BookRecord {
    int64_t id = 0;
    std::string path;
    int64_t totalDurationSamples = 0;
    int64_t fileCount = 0;
    int64_t updatedAt = 0;
};

struct AudioFileRecord {
    int64_t id = 0;
    int64_t bookId = 0;
    std::string path;
    int64_t fileOrder = 0;
    int64_t durationSamples = 0;
    int64_t startSample = 0;
    int64_t endSample = 0;
    int64_t fileSize = 0;
    int64_t modifiedAt = 0;
    bool isDecoded = false;
};

class AudioLibraryDatabase {
  public:
    explicit AudioLibraryDatabase(const std::string& dbPath);
    ~AudioLibraryDatabase();

    // Disable copy semantics
    AudioLibraryDatabase(const AudioLibraryDatabase&) = delete;
    AudioLibraryDatabase& operator=(const AudioLibraryDatabase&) = delete;

    void beginTransaction();
    void commitTransaction();
    void rollbackTransaction();

    std::optional<BookRecord> findBook(const std::string& path);
    int64_t insertBook(const std::string& path, int64_t totalDuration, int64_t fileCount,
                       int64_t updatedAt);
    void updateBook(int64_t bookId, int64_t totalDuration, int64_t fileCount, int64_t updatedAt);

    std::vector<AudioFileRecord> getFilesForBook(int64_t bookId);
    int64_t insertFile(const AudioFileRecord& file);
    void updateFile(const AudioFileRecord& file);
    void deleteFile(int64_t fileId);

    std::vector<AudioFileRecord> findFilesIntersecting(int64_t bookId, int64_t startSample,
                                                       int64_t endSample);

  private:
    class Impl;
    std::unique_ptr<Impl> pImpl;
};