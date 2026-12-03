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

    // Сканирует каталог, сортирует файлы естественным порядком, сверяет с БД
    // и определяет, с какого файла нужно продолжить декодирование.
    void prepare();

    // Декодирует следующий по порядку файл и атомарно фиксирует результат в кэше и БД.
    // Возвращает true, если файл был декодирован, и false, если все файлы уже готовы.
    bool decodeNext();

    // Удобный метод для полного декодирования всех оставшихся файлов.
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