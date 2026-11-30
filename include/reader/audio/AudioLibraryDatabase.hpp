#pragma once

#include <string>
#include <vector>
#include <cstdint>
#include <optional>
#include <memory>

struct BookRecord {
    int64_t id;
    std::string path;
    int64_t totalDurationSamples;
    int64_t fileCount;
    int64_t updatedAt;
};

struct AudioFileRecord {
    int64_t id;
    int64_t bookId;
    std::string path;
    int64_t fileOrder;
    int64_t durationSamples;
    int64_t startSample;
    int64_t endSample;
    int64_t fileSize;
    int64_t modifiedAt;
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
    int64_t insertBook(const std::string& path, int64_t totalDuration, int64_t fileCount, int64_t updatedAt);
    void updateBook(int64_t bookId, int64_t totalDuration, int64_t fileCount, int64_t updatedAt);

    std::vector<AudioFileRecord> getFilesForBook(int64_t bookId);
    void insertFile(const AudioFileRecord& file);
    void updateFile(const AudioFileRecord& file);
    void deleteFile(int64_t fileId);

    std::vector<AudioFileRecord> findFilesIntersecting(int64_t bookId, int64_t startSample, int64_t endSample);

private:
    class Impl;
    std::unique_ptr<Impl> pImpl;
};
