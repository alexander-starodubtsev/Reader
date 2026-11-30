#include "reader/audio/AudioLibraryDatabase.hpp"
#include "reader/audio/AudioSource.hpp"
#include "reader/audio/AudioTranscriber.hpp"
#include <exception>
#include <iostream>

int main() {
    try {
        // Initialize the Whisper transcriber with the model path
        AudioTranscriber transcriber("external/whisper.cpp/models/ggml-base.bin");

        // Initialize SQLite database for metadata caching (WAL mode enabled for speed)
        AudioLibraryDatabase database("data/audio_library.db");

        // Initialize the audio source book (scans directory, matches with SQLite)
        AudioSource book("books/my-book", transcriber, database);

        // Display basic book statistics
        std::cout << "Total duration (seconds): " << book.duration() << "\n";
        std::cout << "Total samples: " << book.durationSamples() << "\n";
        std::cout << "Total audio files: " << book.fileCount() << "\n";

        // Transcribe multiple small chunks efficiently (e.g. 30th minute, 60 seconds duration)
        std::string text = book.transcribe(30.0 * 60.0, 60.0);
        std::cout << "Transcription result:\n" << text << "\n";

    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << "\n";
        return 1;
    }
    return 0;
}
