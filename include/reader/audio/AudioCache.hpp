#pragma once

#include <cstdint>
#include <filesystem>

namespace reader::audio {

constexpr int kSampleRate = 16000;
constexpr const char* kCacheDirName = ".audio_cache";

inline std::filesystem::path getCacheDir(const std::filesystem::path& bookDir) {
    return bookDir / kCacheDirName;
}

inline std::filesystem::path getCacheFilePath(const std::filesystem::path& bookDir,
                                              const std::filesystem::path& audioFilePath) {
    return getCacheDir(bookDir) / (audioFilePath.filename().string() + ".bin");
}

inline std::filesystem::path getTempCacheFilePath(const std::filesystem::path& cacheFilePath) {
    std::filesystem::path tmpPath = cacheFilePath;
    tmpPath += ".tmp";
    return tmpPath;
}

inline double samplesToSeconds(int64_t samples) noexcept {
    return static_cast<double>(samples) / static_cast<double>(kSampleRate);
}

} // namespace reader::audio