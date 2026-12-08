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
    const std::string bookDir{"books/wav-book"};
    const std::string modelPath{"external/whisper.cpp/models/ggml-tiny.bin"};

    try {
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
        if (bd.fileCount() > 3)
            std::cout << "  ...\n";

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

        std::ofstream transcript("transcript.txt", std::ios::app);
        if (!transcript) {
            std::cerr << "Cannot open transcript.txt\n";
            return EXIT_FAILURE;
        }

        int chunkIdx = 0;
        while (!transcribeDec.finished()) {
            auto samples = transcribeDec.decodeNext(kWhisperChunk);
            if (samples.empty())
                break; // конец книги

            std::string text = transcriber.transcribeSamples(samples);
            if (!text.empty()) {
                transcript << text;
                if (text.back() != '\n')
                    transcript << '\n';
                transcript.flush();
            }

            ++chunkIdx;
            if (chunkIdx % kSaveEveryNChunks == 0) {
                double pos = transcribeDec.getPosition();
                bd.savePosition(AudioFilesBase::kKeyTranscribe, pos);
                printProgress(pos, bd.totalSeconds());
            }
        }
        bd.savePosition(AudioFilesBase::kKeyTranscribe, transcribeDec.getPosition());
        std::cout << "Transcription complete: " << transcribeDec.getPosition()
                  << " s -> transcript.txt\n";

        // ============================================================
        //  2) «ПРОСЛУШИВАНИЕ» — только декодирование, без аудио-выхода.
        //     Это паттерн из твоего изначального примера: 5 с слушаем,
        //     55 с пропускаем. Показывает текущий API плеерного Decoder'а.
        // ============================================================
        std::cout << "\n=== Playback-style sweep ===\n";

        Decoder playDec(bd, AudioTarget::playback());
        double listenPos = bd.loadPosition(AudioFilesBase::kKeyListen);
        if (listenPos > 0.0) {
            playDec.seekTo(listenPos);
            std::cout << "Resuming listen at " << listenPos << " s\n";
        }

        while (!playDec.finished()) {
            auto samples = playDec.decodeNext(5.0);
            if (samples.empty())
                break;

            auto [fileIdx, offset] = playDec.currentFilePos();
            std::cout << "  decoded " << samples.size() / 2 << " samples" << "  (file " << fileIdx
                      << ", offset " << std::fixed << std::setprecision(1) << offset << " s)\n";

            playDec.jump_forward(55.0);
        }

        bd.savePosition(AudioFilesBase::kKeyListen, playDec.getPosition());
        std::cout << "Sweep done. Listen position saved: " << playDec.getPosition() << " s\n";
    } catch (const std::exception& e) {
        std::cerr << "FATAL: " << e.what() << "\n";
        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}
