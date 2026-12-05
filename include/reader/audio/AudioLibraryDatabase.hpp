#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

/**
 * @brief Represents metadata associated with an audio book.
 *
 * Stores the book's database identifier, directory path, total decoded
 * duration, number of audio files, and last update timestamp.
 */
struct BookRecord {
    /// Unique database identifier of the book.
    int64_t id = 0;

    /// Absolute path to the book directory.
    std::string path;

    /// Total decoded duration of the book in samples.
    int64_t totalDurationSamples = 0;

    /// Total number of audio files associated with the book.
    int64_t fileCount = 0;

    /// Unix timestamp of the last database update.
    int64_t updatedAt = 0;
};

/**
 * @brief Represents metadata and decoding state of an audio file.
 *
 * Stores file information and its position in the continuous audio
 * timeline of a book.
 */
struct AudioFileRecord {
    /// Unique database identifier of the audio file.
    int64_t id = 0;

    /// Database identifier of the book containing this file.
    int64_t bookId = 0;

    /// Absolute path to the source audio file.
    std::string path;

    /// Position of the file in the book's decoding order.
    int64_t fileOrder = 0;

    /// Decoded audio duration in samples.
    int64_t durationSamples = 0;

    /// Starting sample position in the book's audio timeline.
    int64_t startSample = 0;

    /// Ending sample position in the book's audio timeline.
    int64_t endSample = 0;

    /// Source file size in bytes.
    int64_t fileSize = 0;

    /// Unix timestamp of the source file's last modification.
    int64_t modifiedAt = 0;

    /// Indicates whether the audio file has been successfully decoded.
    bool isDecoded = false;
};

/**
 * @brief Provides database operations for managing audio library metadata.
 *
 * AudioLibraryDatabase stores book records, audio file records, and their
 * decoding information in an SQLite database.
 *
 * The implementation uses the PImpl idiom to hide database-specific
 * implementation details from the public interface.
 */
class AudioLibraryDatabase {
  public:
    /**
     * @brief Opens or creates an audio library database.
     *
     * Initializes the database connection, configures SQLite settings,
     * and creates the required tables and indexes if they do not exist.
     *
     * @param dbPath Path to the SQLite database file.
     *
     * @throws std::runtime_error If the database cannot be initialized.
     */
    explicit AudioLibraryDatabase(const std::string& dbPath);

    /**
     * @brief Destroys the database object and releases its resources.
     */
    ~AudioLibraryDatabase();

    /**
     * @brief Copy construction is disabled.
     */
    AudioLibraryDatabase(const AudioLibraryDatabase&) = delete;

    /**
     * @brief Copy assignment is disabled.
     */
    AudioLibraryDatabase& operator=(const AudioLibraryDatabase&) = delete;

    /**
     * @brief Begins an immediate database transaction.
     *
     * @throws std::runtime_error If the transaction cannot be started.
     */
    void beginTransaction();

    /**
     * @brief Commits the current database transaction.
     *
     * @throws std::runtime_error If the transaction cannot be committed.
     */
    void commitTransaction();

    /**
     * @brief Rolls back the current database transaction.
     *
     * @throws std::runtime_error If the transaction cannot be rolled back.
     */
    void rollbackTransaction();

    /**
     * @brief Finds a book by its directory path.
     *
     * @param path Path to the book directory.
     * @return Book record if found; std::nullopt otherwise.
     */
    std::optional<BookRecord> findBook(const std::string& path);

    /**
     * @brief Inserts a new book record into the database.
     *
     * @param path Path to the book directory.
     * @param totalDuration Total decoded duration in samples.
     * @param fileCount Number of audio files associated with the book.
     * @param updatedAt Unix timestamp of the update.
     * @return ID of the newly inserted book record.
     *
     * @throws std::runtime_error If the database operation fails.
     */
    int64_t insertBook(const std::string& path, int64_t totalDuration, int64_t fileCount,
                       int64_t updatedAt);

    /**
     * @brief Updates an existing book record.
     *
     * @param bookId ID of the book to update.
     * @param totalDuration Updated decoded duration in samples.
     * @param fileCount Updated number of audio files.
     * @param updatedAt Unix timestamp of the update.
     *
     * @throws std::runtime_error If the database operation fails.
     */
    void updateBook(int64_t bookId, int64_t totalDuration, int64_t fileCount, int64_t updatedAt);

    /**
     * @brief Retrieves all audio file records associated with a book.
     *
     * Records are returned in ascending file order.
     *
     * @param bookId ID of the book.
     * @return Vector of audio file records.
     *
     * @throws std::runtime_error If the database operation fails.
     */
    std::vector<AudioFileRecord> getFilesForBook(int64_t bookId);

    /**
     * @brief Inserts a new audio file record.
     *
     * @param file Audio file record to insert.
     * @return ID of the newly inserted record.
     *
     * @throws std::runtime_error If the database operation fails.
     */
    int64_t insertFile(const AudioFileRecord& file);

    /**
     * @brief Updates an existing audio file record.
     *
     * @param file Audio file record containing the updated values.
     *
     * @throws std::runtime_error If the database operation fails.
     */
    void updateFile(const AudioFileRecord& file);

    /**
     * @brief Deletes an audio file record by its database ID.
     *
     * @param fileId ID of the audio file record to delete.
     *
     * @throws std::runtime_error If the database operation fails.
     */
    void deleteFile(int64_t fileId);

    /**
     * @brief Finds audio files that intersect a specified sample range.
     *
     * Returns records belonging to the specified book whose sample ranges
     * overlap the half-open interval [startSample, endSample).
     * Results are ordered by file order.
     *
     * @param bookId ID of the book.
     * @param startSample Start of the requested sample range.
     * @param endSample End of the requested sample range.
     * @return Vector of intersecting audio file records.
     *
     * @throws std::runtime_error If the database operation fails.
     */
    std::vector<AudioFileRecord> findFilesIntersecting(int64_t bookId, int64_t startSample,
                                                       int64_t endSample);

  private:
    /// Forward declaration of the private database implementation.
    class Impl;

    /// Pointer to the private database implementation.
    std::unique_ptr<Impl> pImpl;
};
