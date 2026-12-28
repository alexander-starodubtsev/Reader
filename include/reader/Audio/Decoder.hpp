#pragma once

/**
 * @file
 * @brief Single-threaded FFmpeg audio decoder and resampler.
 * @addtogroup group_core_audio
 * @{
 */

#include "reader/Audio/AudioTarget.hpp"

#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

class AudioFilesBase;

/**
 * @brief Decodes audio files from an audiobook.
 *
 * Uses AudioFilesBase to retrieve file ordering and metadata.
 * Audio decoding and resampling are performed using FFmpeg.
 *
 * All decoded audio is converted to the specified target format.
 *
 * The decoder maintains an absolute playback position relative to
 * the beginning of the audiobook.
 *
 * The class is not thread-safe. Each Decoder instance must be used
 * from a single thread. Multiple instances can share the same
 * AudioFilesBase object.
 *
 * Operations involving I/O or audio processing may throw
 * std::runtime_error if an error occurs.
 */
class Decoder {
  public:
    /**
     * @brief Constructs an audio decoder.
     *
     * Initializes the decoder using the specified audio database
     * and target audio format.
     *
     * @param audioFilesBase Reference to a prepared AudioFilesBase instance.
     *        The referenced object must outlive the Decoder instance.
     * @param target Target audio format. Defaults to the Whisper format.
     *
     * @throws std::runtime_error If the target format is invalid
     *         or decoder resources cannot be allocated.
     */
    explicit Decoder(AudioFilesBase& audioFilesBase, AudioTarget target = AudioTarget::whisper());

    /**
     * @brief Destroys the decoder and releases allocated resources.
     */
    ~Decoder();

    /**
     * @brief Copy constructor is disabled.
     */
    Decoder(const Decoder&) = delete;

    /**
     * @brief Copy assignment operator is disabled.
     */
    Decoder& operator=(const Decoder&) = delete;

    /**
     * @brief Move constructor.
     */
    Decoder(Decoder&&) noexcept;

    /**
     * @brief Move assignment operator.
     */
    Decoder& operator=(Decoder&&) noexcept;

    /**
     * @brief Decodes the next portion of audio.
     *
     * Decodes the requested duration and returns audio samples
     * in the target format (float32, interleaved).
     *
     * The returned number of samples may be smaller than requested
     * when the end of the audiobook is reached.
     *
     * @param seconds Duration of audio to decode, in seconds.
     *
     * @return Decoded audio samples. Returns an empty vector when
     *         the decoder has finished processing the audiobook.
     *
     * @throws std::runtime_error If the duration is invalid or
     *         audio decoding fails.
     */
    std::vector<float> decodeNext(double seconds);

    /**
     * @brief Moves the playback position forward.
     *
     * @param seconds Number of seconds to move forward.
     * @param exact If true, performs an accurate seek.
     *              If false, seeks to the nearest keyframe.
     *
     * @throws std::runtime_error If the seek operation fails.
     */
    void jump_forward(double seconds, bool exact = true);

    /**
     * @brief Moves the playback position backward.
     *
     * @param seconds Number of seconds to move backward.
     * @param exact If true, performs an accurate seek.
     *              If false, seeks to the nearest keyframe.
     *
     * @throws std::runtime_error If the seek operation fails.
     */
    void jump_back(double seconds, bool exact = true);

    /**
     * @brief Sets the playback position to an absolute timestamp.
     *
     * The timestamp is measured in seconds from the beginning
     * of the audiobook.
     *
     * @param absSeconds Target position in seconds.
     * @param exact If true, performs an accurate seek.
     *              If false, seeks to the nearest keyframe.
     *
     * @throws std::runtime_error If the target position is invalid
     *         or the seek operation fails.
     */
    void seekTo(double absSeconds, bool exact = true);

    /**
     * @brief Resets the playback position to the beginning
     *        of the audiobook.
     *
     * @throws std::runtime_error If the seek operation fails.
     */
    void reset();

    /**
     * @brief Checks whether the audiobook has been fully decoded.
     *
     * @return True if the playback position has reached the end
     *         of the audiobook, otherwise false.
     */
    bool finished() const;

    /**
     * @brief Gets the current absolute playback position.
     *
     * @return Current playback position in seconds from the
     *         beginning of the audiobook.
     */
    double getPosition() const;

    /**
     * @brief Gets the total duration of the audiobook.
     *
     * @return Total audiobook duration in seconds.
     */
    double totalTime() const;

    /**
     * @brief Gets the current file index and playback position
     *        within that file.
     *
     * @return A pair containing the file index and the relative
     *         playback position in seconds. Returns {-1, 0.0}
     *         if no file has been opened.
     */
    std::pair<int, double> currentFilePos() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/** @} */ // group_core_audio
