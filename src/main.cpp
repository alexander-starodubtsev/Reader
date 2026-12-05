#include "reader/audio/AudioDecoder.hpp"
#include "reader/audio/AudioLibraryDatabase.hpp"
#include "reader/audio/AudioSegmentTranscriber.hpp"
#include "reader/audio/AudioTranscriber.hpp"

#include <atomic>
#include <chrono>
#include <exception>
#include <iostream>
#include <thread>

int main() {
    try {
        std::string modelPath = WHISPER_MODEL_PATH;
        std::string dbPath = "data/audio_library.db";
        std::string bookDirectory = "books/my-book";

        std::cout << "[Main] Инициализация компонентов...\n";

        AudioLibraryDatabase decoderDb(dbPath);
        AudioLibraryDatabase transcriberDb(dbPath);

        AudioTranscriber transcriber(modelPath);

        AudioDecoder decoder(bookDirectory, decoderDb);
        AudioSegmentTranscriber segmentTranscriber(bookDirectory, transcriber, transcriberDb);

        std::cout << "[Main] Книга подготовлена. Всего файлов в очереди: " << decoder.totalFiles()
                  << "\n";

        decoder.prepare();
        while (bool decodedSomething = decoder.decodeNext()) {
        }

        double currentPositionSeconds = 0.0;
        constexpr double chunkDurationSeconds = 15.0;

        for (int i{}; i < 10; ++i) {
            auto result =
                segmentTranscriber.transcribe(currentPositionSeconds, chunkDurationSeconds);

            if (result.status == TranscribeStatus::Success) {
                std::cout << "\n[Transcribe " << currentPositionSeconds << "s]: " << result.text
                          << "\n";
                currentPositionSeconds += 100;

            } else if (result.status == TranscribeStatus::NotDecoded) {
                std::cout << "[TranscriberThread] Участок еще не декодирован (уже готово секунд: "
                          << result.decodedSeconds << "). Ждем декодер...\n";

            } else if (result.status == TranscribeStatus::OutOfBounds) {
                std::cout << "[TranscriberThread] Достигнут конец книги.\n";
                break;

            } else {
                std::cerr << "[TranscriberThread] Ошибка транскрипции (статус книги не "
                             "найден).\n";
            }
        }
        std::cout << "[Main] Программа успешно завершила работу.\n";

    } catch (const std::exception& e) {
        std::cerr << "[Fatal Error] " << e.what() << '\n';
        return 1;
    }

    return 0;
}
