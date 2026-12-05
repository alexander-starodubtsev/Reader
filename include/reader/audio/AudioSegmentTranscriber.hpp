#pragma once

#include "reader/audio/AudioLibraryDatabase.hpp"
#include "reader/audio/AudioTranscriber.hpp"
#include <cstdint>
#include <filesystem>
#include <string>

/**
 * @brief Represents the outcome of an audio transcription request.
 */
enum class TranscribeStatus {
    /// The requested audio segment was successfully transcribed.
    Success,

    /// The requested audio segment has not been decoded yet.
    NotDecoded,

    /// The requested audio range exceeds the total duration of the book.
    OutOfBounds,

    /// The book has not been registered in the database.
    BookNotFound
};

/**
 * @brief Contains the result and metadata of a transcription request.
 *
 * Stores the transcription status, recognized text, and decoding progress
 * information required to coordinate audio decoding and transcription.
 */
struct TranscribeResult {
    /// Status of the transcription request.
    TranscribeStatus status = TranscribeStatus::BookNotFound;

    /// Transcribed text. Empty if transcription was not successful.
    std::string text;

    /// Total duration of decoded audio currently available in the database.
    double decodedSeconds = 0.0;

    /// Indicates whether all audio files belonging to the book have been decoded.
    bool bookFullyDecoded = false;
};

/**
 * @brief Transcribes audio segments from a book directory.
 *
 * AudioSegmentTranscriber retrieves decoded audio samples from the binary
 * cache, combines samples from multiple files when necessary, and passes
 * the resulting segment to AudioTranscriber.
 *
 * Requests for audio that has not been decoded yet return
 * TranscribeStatus::NotDecoded without throwing an exception.
 */
class AudioSegmentTranscriber {
  public:
    /**
     * @brief Constructs an AudioSegmentTranscriber.
     *
     * @param directoryPath Path to the book directory.
     * @param transcriber Reference to the audio transcription engine.
     * @param database Reference to the audio library database.
     */
    AudioSegmentTranscriber(const std::string& directoryPath, AudioTranscriber& transcriber,
                            AudioLibraryDatabase& database);

    /**
     * @brief Destroys the AudioSegmentTranscriber.
     */
    ~AudioSegmentTranscriber() = default;

    /**
     * @brief Copy construction is disabled.
     */
    AudioSegmentTranscriber(const AudioSegmentTranscriber&) = delete;

    /**
     * @brief Copy assignment is disabled.
     */
    AudioSegmentTranscriber& operator=(const AudioSegmentTranscriber&) = delete;

    /**
     * @brief Transcribes a segment of the book's audio.
     *
     * Retrieves samples from the interval [startSeconds,
     * startSeconds + durationSeconds). If the requested interval
     * intersects multiple audio files, their samples are combined
     * into a single buffer before transcription.
     *
     * @param startSeconds Start position of the requested segment in seconds.
     * @param durationSeconds Duration of the requested segment in seconds.
     * @return Transcription result containing the status, recognized text,
     * and decoding progress information.
     *
     * @throws std::invalid_argument If either argument is not a finite number.
     * @throws std::out_of_range If startSeconds is negative or
     * durationSeconds is not strictly positive.
     * @throws std::runtime_error If reading cached audio or transcription fails.
     *
     * @note Returns TranscribeStatus::NotDecoded if the requested audio
     * is not yet available.
     * @note Returns TranscribeStatus::OutOfBounds if the requested range
     * exceeds the fully decoded book.
     */
    TranscribeResult transcribe(double startSeconds, double durationSeconds);

  private:
    /// Path to the book directory.
    std::filesystem::path directoryPath_;

    /// Absolute path to the book directory, used for database lookups.
    std::string absBookPath_;

    /// Reference to the audio transcription engine.
    AudioTranscriber& transcriber_;

    /// Reference to the audio library database.
    AudioLibraryDatabase& database_;
};
