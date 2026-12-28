#pragma once

/**
 * @file
 * @brief Audiobook file metadata, scanning and progress persistence.
 * @addtogroup group_core_audio
 * @{
 */

#include "reader/Audio/FileInfo.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

class BookStore;

/**
 * @brief Manages audiobook file metadata and playback progress.
 *
 * Stores audiobook metadata in an SQLite database located in
 * the .book_cache directory inside the audiobook directory.
 *
 * The class is responsible for scanning audio files, maintaining
 * their metadata, detecting file changes, and providing access
 * to audiobook information.
 *
 * The database must be initialized by calling prepare() before
 * using other database operations.
 *
 * All public methods are thread-safe. Multiple Decoder instances
 * can access the same AudioFilesBase instance concurrently.
 *
 * Operations involving file I/O, SQLite, or FFmpeg may throw
 * std::runtime_error if an error occurs.
 */
class AudioFilesBase {
  public:
    /**
     * @brief Key used to store and retrieve listening progress.
     */
    static constexpr const char* kKeyListen = "listen";

    /**
     * @brief Key used to store and retrieve transcription progress.
     */
    static constexpr const char* kKeyTranscribe = "transcribe";

    /**
     * @brief Constructs an AudioFilesBase instance that owns its BookStore.
     *
     * Stores the absolute path to the audiobook directory.
     * Does not initialize the database.
     *
     * @param bookDir Path to the audiobook directory.
     *
     * @throws std::runtime_error If the directory path is empty
     *         or cannot be resolved.
     */
    explicit AudioFilesBase(const std::string& bookDir);

    /**
     * @brief Constructs an AudioFilesBase that shares an existing BookStore.
     *
     * Avoids opening a second SQLite connection to `.book_cache/meta.db`.
     * The referenced BookStore must outlive this AudioFilesBase.
     *
     * @param store BookStore for the same audiobook directory.
     */
    explicit AudioFilesBase(BookStore& store);

    /**
     * @brief Destroys the AudioFilesBase instance.
     *
     * Releases the database connection and allocated resources.
     */
    ~AudioFilesBase();

    /**
     * @brief Copy constructor is disabled.
     */
    AudioFilesBase(const AudioFilesBase&) = delete;

    /**
     * @brief Copy assignment operator is disabled.
     */
    AudioFilesBase& operator=(const AudioFilesBase&) = delete;

    /**
     * @brief Move constructor.
     */
    AudioFilesBase(AudioFilesBase&&) noexcept;

    /**
     * @brief Move assignment operator.
     */
    AudioFilesBase& operator=(AudioFilesBase&&) noexcept;

    /**
     * @brief Initializes the database and synchronizes it with disk contents.
     *
     * Creates the cache directory and SQLite database if they do not
     * exist. Scans the audiobook directory and updates the database
     * with detected file changes.
     *
     * This method can be called multiple times.
     *
     * @throws std::runtime_error If database initialization,
     *         file scanning, or metadata extraction fails.
     */
    void prepare();

    /**
     * @brief Synchronizes the database with the audiobook directory.
     *
     * Adds new files, removes entries for missing files,
     * and updates metadata for modified files.
     *
     * @return True if the database was modified, otherwise false.
     *
     * @throws std::runtime_error If file scanning, metadata extraction,
     *         or database operations fail.
     */
    bool refresh();

    /**
     * @brief Checks whether the database metadata is outdated.
     *
     * Compares the stored file information with the current
     * audiobook directory contents without modifying the database.
     *
     * @return True if files have been added, removed, or modified,
     *         or if the database has not been initialized.
     */
    bool isStale() const;

    /**
     * @brief Gets the number of audio files in the audiobook.
     *
     * @return Number of registered audio files.
     *
     * @throws std::runtime_error If prepare() has not been called
     *         or the database query fails.
     */
    int fileCount() const;

    /**
     * @brief Gets metadata for a specific audio file.
     *
     * @param index File index within the audiobook.
     *
     * @return File metadata.
     *
     * @throws std::runtime_error If prepare() has not been called,
     *         the file index does not exist, or the database query fails.
     */
    FileInfo getFile(int index) const;

    /**
     * @brief Gets metadata for all registered audio files.
     *
     * Files are returned in audiobook order.
     *
     * @return Vector containing metadata for all audio files.
     *
     * @throws std::runtime_error If prepare() has not been called
     *         or the database query fails.
     */
    std::vector<FileInfo> allFiles() const;

    /**
     * @brief Gets the total duration of the audiobook.
     *
     * @return Total duration of all registered audio files in seconds.
     *
     * @throws std::runtime_error If prepare() has not been called
     *         or the database query fails.
     */
    double totalSeconds() const;

    /**
     * @brief Gets the absolute start time of a specific audio file.
     *
     * Calculates the sum of durations of all files preceding
     * the specified file index.
     *
     * @param index File index within the audiobook.
     *
     * @return Start position of the file in seconds from the
     *         beginning of the audiobook.
     *
     * @throws std::runtime_error If prepare() has not been called
     *         or the database query fails.
     */
    double absoluteStartTime(int index) const;

    /**
     * @brief Converts an absolute playback position into a file position.
     *
     * Finds the audio file containing the specified position
     * and calculates the relative offset within that file.
     *
     * The requested position is clamped to the audiobook duration.
     *
     * @param absSeconds Absolute playback position in seconds.
     *
     * @return A pair containing the file index and the relative
     *         position within that file in seconds.
     *         Returns {-1, 0.0} if the audiobook contains no files.
     *
     * @throws std::runtime_error If prepare() has not been called
     *         or the database query fails.
     */
    std::pair<int, double> locateByTime(double absSeconds) const;

    /**
     * @brief Saves playback or transcription progress.
     *
     * Progress is stored separately for each key.
     *
     * @param key Progress identifier. Use kKeyListen or
     *            kKeyTranscribe for predefined progress types.
     * @param seconds Absolute position in seconds.
     *
     * @throws std::runtime_error If prepare() has not been called
     *         or the database operation fails.
     */
    void savePosition(const std::string& key, double seconds);

    /**
     * @brief Loads playback or transcription progress.
     *
     * @param key Progress identifier.
     *
     * @return Saved position in seconds, or 0.0 if no valid
     *         progress entry exists.
     *
     * @throws std::runtime_error If prepare() has not been called
     *         or the database query fails.
     */
    double loadPosition(const std::string& key) const;

    /**
     * @brief Gets a metadata value associated with the audiobook.
     *
     * @param key Metadata key.
     *
     * @return Stored metadata value, or an empty string if
     *         the key does not exist.
     *
     * @throws std::runtime_error If prepare() has not been called
     *         or the database query fails.
     */
    std::string bookMeta(const std::string& key) const;

    /**
     * @brief Stores a metadata value associated with the audiobook.
     *
     * If the specified key already exists, its value is replaced.
     *
     * @param key Metadata key.
     * @param value Metadata value.
     *
     * @throws std::runtime_error If prepare() has not been called
     *         or the database operation fails.
     */
    void setBookMeta(const std::string& key, const std::string& value);

    /**
     * @brief Gets the absolute path to the audiobook directory.
     *
     * @return Reference to the audiobook directory path.
     */
    const std::string& bookDir() const;

    /**
     * @brief Gets the path to the audiobook cache directory.
     *
     * @return Reference to the cache directory path.
     */
    const std::string& cacheDir() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/** @} */ // group_core_audio
