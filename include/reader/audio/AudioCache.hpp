#pragma once

#include <cstdint>
#include <filesystem>

namespace fs = std::filesystem;

namespace reader {
namespace audio {

constexpr int kSampleRate = 16000;
constexpr const char* kCacheDirName = ".audio_cache";

inline fs::path getCacheDir(const fs::path& bookDir) {
    return bookDir / kCacheDirName;
}

inline fs::path getCacheFilePath(const fs::path& bookDir,
                                              const fs::path& audioFilePath) {
    return getCacheDir(bookDir) / (audioFilePath.filename().string() + ".bin");
}

inline fs::path getTempCacheFilePath(const fs::path& cacheFilePath) {
    fs::path tmpPath = cacheFilePath;
    tmpPath += ".tmp";
    return tmpPath;
}

inline double samplesToSeconds(int64_t samples) noexcept {
    return static_cast<double>(samples) / static_cast<double>(kSampleRate);
}

} // namespace audio
} // namespace reader
