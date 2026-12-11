#include "reader/Timer.hpp"
#include <reader/Audio/AudioFilesBase.hpp>
#include <reader/Audio/AudioTarget.hpp>
#include <reader/Audio/AudioTranscriber.hpp>
#include <reader/Audio/Decoder.hpp>

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>

#include "reader/Logging/logging.hpp"

namespace {

// Whisper обучен на окне 30 секунд — режем книгу именно так.
constexpr double kWhisperChunk = 30.0;

// Как часто сохранять прогресс транскрипции (в чанках).
constexpr int kSaveEveryNChunks = 10;

void printProgress(double pos, double total) {
    double pct = total > 0.0 ? (100.0 * pos / total) : 0.0;
    std::cout << "  [" << std::fixed << std::setprecision(1) << pct << "%] " << pos << " / "
              << total << " s\n";
}

} // namespace

int main() {
    const std::string bookDir{"books/my-book"};
    const std::string modelPath{"external/whisper.cpp/models/ggml-tiny.bin"};

    try {
        // ---- подготовка для логирования ----
        Logging::Init();
        spdlog::info("Application started");

        // ---- Подготовка БД (быстро при повторных запусках — только diff) ----
        AudioFilesBase bd(bookDir);
        bd.prepare();

        std::cout << "Book: " << bd.fileCount() << " files, " << std::fixed << std::setprecision(1)
                  << bd.totalSeconds() << " s total\n";
        for (int i = 0; i < std::min(bd.fileCount(), 3); ++i) {
            auto f = bd.getFile(i);
            std::cout << "  [" << i << "] " << f.relPath << "  (" << f.codec << ", " << f.duration
                      << " s)\n";
        }
        if (bd.fileCount() > 3) {
            std::cout << "  ...\n";
        }

        // ============================================================
        //  1) ТРАНСКРИПЦИЯ (whisper-формат: 16 kHz, mono, F32)
        // ============================================================
        std::cout << "\n=== Transcription ===\n";

        AudioTranscriber transcriber(modelPath);
        Decoder transcribeDec(bd, AudioTarget::whisper());

        // Resume: продолжаем с того места, где остановились в прошлый раз.
        double resumePos = bd.loadPosition(AudioFilesBase::kKeyTranscribe);
        if (resumePos > 0.0) {
            std::cout << "Resuming from " << resumePos << " s\n";
            transcribeDec.seekTo(resumePos);
        }

        ScopedTimer timer;
        int chunkIdx = 0;
        while (!transcribeDec.finished() && chunkIdx < 3) {
            auto samples = transcribeDec.decodeNext(kWhisperChunk);
            if (samples.empty()) {
                break; // конец книги
            }

            std::cout << transcriber.transcribeSamples(samples);

            ++chunkIdx;

            std::cout << "\n";
            timer("30 sec transcribed");
            std::cout << "\n\n";
            std::cout.flush();
        }
        const double pos = transcribeDec.getPosition();
        bd.savePosition(AudioFilesBase::kKeyTranscribe, pos);
        std::cout << "Transcription complete " << pos << "\n";
        printProgress(pos, bd.totalSeconds());
    } catch (const std::exception& e) {
        std::cerr << "FATAL: " << e.what() << "\n";
        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}
