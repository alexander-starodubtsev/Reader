#include "reader/audio/AudioLibraryDatabase.hpp"
#include "reader/audio/AudioSource.hpp"
#include "reader/audio/AudioTranscriber.hpp"
#include <exception>
#include <iostream>

#include <chrono>
#include <string>

class ScopedTimer {
  public:
    explicit ScopedTimer(std::string name)
        : name_(std::move(name)), start_(std::chrono::steady_clock::now()) {
        std::cout << "[START] " << name_ << '\n';
    }

    ~ScopedTimer() {
        auto end = std::chrono::steady_clock::now();

        auto elapsed = std::chrono::duration<double>(end - start_).count();

        std::cout << "[TIME] " << name_ << ": " << elapsed << " sec\n";
    }

  private:
    std::string name_;
    std::chrono::steady_clock::time_point start_;
};

int main() {
    try {
        {
            ScopedTimer timer("Whisper initialization");
            AudioTranscriber transcriber(WHISPER_MODEL_PATH);

            {
                ScopedTimer timer("SQLite initialization");
                AudioLibraryDatabase database("data/audio_library.db");

                {
                    ScopedTimer timer("AudioSource initialization / scan");
                    AudioSource book("books/my-book", transcriber, database);

                    std::cout << "\n========== BOOK INFO ==========\n";

                    std::cout << "Total duration: " << book.duration() << " sec\n";

                    std::cout << "Total samples: " << book.durationSamples() << "\n";

                    std::cout << "Total audio files: " << book.fileCount() << "\n";

                    std::cout << "===============================\n";

                    for (int i = 0; i < 10; ++i) {
                        std::cout << "\n========== CHUNK " << i << " ==========\n";

                        ScopedTimer timer("Transcription chunk " + std::to_string(i));

                        std::string text = book.transcribe(i * 100.0, 10.0);

                        std::cout << "Result:\n" << text << "\n";
                    }
                }
            }
        }

    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << "\n";
        return 1;
    }

    return 0;
}

/*
int main() {
    try {
        // Initialize the Whisper transcriber with the model path
        AudioTranscriber transcriber(WHISPER_MODEL_PATH);

        // Initialize SQLite database for metadata caching (WAL mode enabled for speed)
        AudioLibraryDatabase database("data/audio_library.db");

        // Initialize the audio source book (scans directory, matches with SQLite)
        AudioSource book("books/my-book", transcriber, database);

        // Display basic book statistics
        std::cout << "Total duration (seconds): " << book.duration() << "\n";
        std::cout << "Total samples: " << book.durationSamples() << "\n";
        std::cout << "Total audio files: " << book.fileCount() << "\n";

        // Transcribe multiple small chunks efficiently (e.g. 30th minute, 60 seconds duration)
        for (int i{}; i < 10; ++i) {
            std::cout << "=============================\ni = " << i << std::endl;
            std::string text = book.transcribe(i * 60.0, 60.0);
            std::cout << "Transcription result:\n" << text << "\n";
        }

    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << "\n";
        return 1;
    }
    return 0;
}
*/
