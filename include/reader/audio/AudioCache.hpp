#pragma once

#include <cstdint>
#include <filesystem>

namespace fs = std::filesystem;

namespace reader {
namespace audio {

/**
 * @brief Target sample rate used for decoded audio.
 */
constexpr int kSampleRate = 16000;

/**
 * @brief Name of the directory used to store audio cache files.
 */
constexpr const char* kCacheDirName = ".audio_cache";

/**
 * @brief Returns the cache directory path for a given book directory.
 *
 * @param bookDir Path to the book directory.
 * @return Path to the audio cache directory.
 */
inline fs::path getCacheDir(const fs::path& bookDir) {
    return bookDir / kCacheDirName;
}

/**
 * @brief Returns the cache file path for an audio file.
 *
 * The cache file is stored in the book's cache directory and uses
 * the audio file name with a `.bin` extension.
 *
 * @param bookDir Path to the book directory.
 * @param audioFilePath Path to the source audio file.
 * @return Path to the corresponding cache file.
 */
inline fs::path getCacheFilePath(const fs::path& bookDir,
                                 const fs::path& audioFilePath) {
    return getCacheDir(bookDir) / (audioFilePath.filename().string() + ".bin");
}

/**
 * @brief Returns the temporary cache file path.
 *
 * The temporary file path is created by appending `.tmp` to the
 * specified cache file path.
 *
 * @param cacheFilePath Path to the cache file.
 * @return Path to the temporary cache file.
 */
inline fs::path getTempCacheFilePath(const fs::path& cacheFilePath) {
    fs::path tmpPath = cacheFilePath;
    tmpPath += ".tmp";
    return tmpPath;
}

/**
 * @brief Converts a number of audio samples to seconds.
 *
 * @param samples Number of audio samples.
 * @return Equivalent duration in seconds.
 *
 * @note Uses the sample rate defined by @ref kSampleRate.
 */
inline double samplesToSeconds(int64_t samples) noexcept {
    return static_cast<double>(samples) / static_cast<double>(kSampleRate);
}

} // namespace audio
} // namespace reader
