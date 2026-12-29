#pragma once

/**
 * @file
 * @brief Metadata record for one audio file.
 * @addtogroup group_core_audio
 * @{
 */

#include <cstdint>
#include <string>

/**
 * @brief Stores metadata associated with a single audiobook file.
 *
 * Contains file identification, location, ordering, duration,
 * technical audio properties, file modification information,
 * and optional metadata extracted from audio tags.
 */
struct FileInfo {
    /**
     * @brief Database primary key.
     */
    int64_t id = 0;

    /**
     * @brief File path relative to the audiobook directory.
     */
    std::string relPath;

    /**
     * @brief File order index within the audiobook.
     */
    int index = 0;

    /**
     * @brief Audio file duration in seconds.
     */
    double duration = 0.0;

    /**
     * @brief Audio sample rate in Hz.
     */
    int sampleRate = 0;

    /**
     * @brief Number of audio channels.
     */
    int channels = 0;

    /**
     * @brief Audio codec name.
     *
     * Examples include MP3, AAC, FLAC, and Opus.
     */
    std::string codec;

    /**
     * @brief Audio bitrate in bits per second.
     */
    int64_t bitrate = 0;

    /**
     * @brief File size in bytes.
     */
    int64_t size = 0;

    /**
     * @brief File modification timestamp in Unix time.
     */
    int64_t mtime = 0;

    /**
     * @brief Audio title extracted from file metadata, if available.
     */
    std::string title;
};

/** @} */ // group_core_audio
