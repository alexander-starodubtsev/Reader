#pragma once

#include "reader/audio/AudioLibraryDatabase.hpp"
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

/**
 * @brief Decodes audio files from a book directory and manages their cache.
 *
 * AudioDecoder scans a directory for supported audio files, synchronizes
 * their metadata with the audio library database, and decodes files into
 * a normalized audio format.
 *
 * Decoded audio is stored in binary cache files. The decoder maintains
 * a continuous sequence of decoded samples and can resume decoding
 * from previously cached files.
 */
class AudioDecoder {
  public:
    /**
     * @brief Constructs an AudioDecoder for the specified directory.
     *
     * @param directoryPath Path to the directory containing audio files.
     * @param database Reference to the audio library database.
     *
     * @throws std::runtime_error If the directory does not exist or is not
     * a valid directory.
     */
    AudioDecoder(const std::string& directoryPath, AudioLibraryDatabase& database);

    /**
     * @brief Destroys the AudioDecoder.
     */
    ~AudioDecoder() = default;

    /**
     * @brief Copy construction is disabled.
     */
    AudioDecoder(const AudioDecoder&) = delete;

    /**
     * @brief Copy assignment is disabled.
     */
    AudioDecoder& operator=(const AudioDecoder&) = delete;

    /**
     * @brief Prepares the audio directory for decoding.
     *
     * Scans the directory, identifies supported audio files, synchronizes
     * their records with the database, and validates existing cache files.
     * Valid cached files are reused, while files requiring decoding are
     * added to the decoding queue.
     *
     * @throws std::runtime_error If no supported or decodable audio files
     * are found or a database or filesystem operation fails.
     */
    void prepare();

    /**
     * @brief Decodes the next audio file in the queue.
     *
     * The decoded samples are stored in the binary cache, and the database
     * is updated with the file's decoding status and sample range.
     *
     * @return true if a file was successfully decoded; false if all files
     * have already been processed.
     *
     * @throws std::logic_error If called before @ref prepare().
     * @throws std::runtime_error If decoding, cache writing, or database
     * operations fail.
     */
    bool decodeNext();

    /**
     * @brief Decodes all remaining audio files.
     *
     * Repeatedly calls @ref decodeNext() until the decoding queue is empty.
     *
     * @throws std::logic_error If decoding has not been prepared.
     * @throws std::runtime_error If decoding or related operations fail.
     */
    void decodeAll();

    /**
     * @brief Returns the database ID of the current book.
     *
     * @return Book ID, or -1 if the decoder has not been prepared.
     */
    int64_t bookId() const noexcept { return bookId_; }

    /**
     * @brief Returns the total number of audio files in the decoding queue.
     *
     * @return Total number of audio files.
     */
    size_t totalFiles() const noexcept { return files_.size(); }

    /**
     * @brief Returns the number of files processed by the decoder.
     *
     * @return Number of decoded files.
     */
    size_t decodedFilesCount() const noexcept { return nextFileIndex_; }

    /**
     * @brief Returns the total number of decoded audio samples.
     *
     * @return Number of decoded samples.
     */
    int64_t decodedSamples() const noexcept { return decodedSamples_; }

    /**
     * @brief Returns the total decoded audio duration in seconds.
     *
     * @return Decoded audio duration in seconds.
     */
    double decodedSeconds() const noexcept;

    /**
     * @brief Checks whether all audio files have been decoded.
     *
     * @return true if all files have been processed; false otherwise.
     */
    bool isComplete() const noexcept { return nextFileIndex_ >= files_.size(); }

  private:
    /// Path to the directory containing the source audio files.
    std::filesystem::path directoryPath_;

    /// Reference to the audio library database.
    AudioLibraryDatabase& database_;

    /// Database ID of the current book. -1 indicates an uninitialized decoder.
    int64_t bookId_ = -1;

    /// Audio file records in decoding order.
    std::vector<AudioFileRecord> files_;

    /// Index of the next file to decode.
    size_t nextFileIndex_ = 0;

    /// Total number of decoded samples.
    int64_t decodedSamples_ = 0;
};
