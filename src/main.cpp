#include "reader/Timer.hpp"
#include "reader/audio/AudioLibraryDatabase.hpp"
#include "reader/audio/AudioSource.hpp"
#include "reader/audio/AudioTranscriber.hpp"
#include <exception>
#include <iostream>

int main() {
    try {
        ScopedTimer timer;

        AudioTranscriber transcriber(WHISPER_MODEL_PATH);

        AudioLibraryDatabase database("data/audio_library.db");

        AudioSource book("books/my-book", transcriber, database);

        std::cout << "\n========== BOOK INFO ==========\n";
        std::cout << "Total duration: " << book.duration() << " sec\n";
        std::cout << "Total samples: " << book.durationSamples() << "\n";
        std::cout << "Total audio files: " << book.fileCount() << "\n";
        std::cout << "===============================\n";

        timer("Initialization");
        for (int i = 0; i < 10; ++i) {
            std::cout << "\n========== CHUNK " << i << " ==========\n";

            std::string text = book.transcribe(i * 100.0, 30.0);
            timer("Transcription chunk " + std::to_string(i));

            std::cout << "Result:\n" << text << "\n";
        }

    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << "\n";
        return 1;
    }

    return 0;
}
