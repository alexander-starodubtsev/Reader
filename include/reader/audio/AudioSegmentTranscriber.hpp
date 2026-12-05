#pragma once

#include "reader/audio/AudioLibraryDatabase.hpp"
#include "reader/audio/AudioTranscriber.hpp"
#include <cstdint>
#include <filesystem>
#include <string>

enum class TranscribeStatus {
    Success,      // Участок успешно транскрибирован
    NotDecoded,   // Запрошенный участок еще не декодирован (нужно подождать декодер)
    OutOfBounds,  // Запрос выходит за пределы всей книги (даже после полного декодирования)
    BookNotFound  // Книга не зарегистрирована в БД (декодер еще не запускал prepare())
};

struct TranscribeResult {
    TranscribeStatus status = TranscribeStatus::BookNotFound;
    std::string text;

    // Метаданные для балансировки ресурсов между декодером и транскрибатором:
    double decodedSeconds = 0.0; // Сколько секунд аудио уже готово в БД
    bool bookFullyDecoded = false; // Завершено ли декодирование всех файлов книги
};

class AudioSegmentTranscriber {
  public:
    AudioSegmentTranscriber(const std::string& directoryPath, AudioTranscriber& transcriber,
                            AudioLibraryDatabase& database);
    ~AudioSegmentTranscriber() = default;

    AudioSegmentTranscriber(const AudioSegmentTranscriber&) = delete;
    AudioSegmentTranscriber& operator=(const AudioSegmentTranscriber&) = delete;

    // Транскрибирует отрезок [startSeconds, startSeconds + durationSeconds].
    // Прозрачно склеивает сэмплы, если отрезок попадает на границу нескольких файлов.
    // Если данные еще не готовы, возвращает TranscribeStatus::NotDecoded без исключения.
    TranscribeResult transcribe(double startSeconds, double durationSeconds);

  private:
    std::filesystem::path directoryPath_;
    std::string absBookPath_;
    AudioTranscriber& transcriber_;
    AudioLibraryDatabase& database_;
};