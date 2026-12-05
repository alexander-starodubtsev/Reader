 #pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace reader::test {

class TempDirectory {
public:
    TempDirectory();
    ~TempDirectory();
    TempDirectory(const TempDirectory&) = delete;
    TempDirectory& operator=(const TempDirectory&) = delete;
    TempDirectory(TempDirectory&&) noexcept;
    TempDirectory& operator=(TempDirectory&&) noexcept;

    const std::filesystem::path& path() const noexcept { return path_; }
    std::filesystem::path file(const std::string& name) const;

private:
    std::filesystem::path path_;
};

// WAV — программная генерация
void writeSineWav(const std::filesystem::path& path, double seconds,
                  int sampleRate = 16000, double freqHz = 440.0);
void writeSilenceWav(const std::filesystem::path& path, double seconds,
                     int sampleRate = 16000);
void writeGarbage(const std::filesystem::path& path, size_t bytes = 4096);

// ffmpeg CLI
bool ffmpegAvailable();
bool convertWithFfmpeg(const std::filesystem::path& in, const std::filesystem::path& out,
                       const std::string& extraArgs = "");
bool writeVideoOnlyMp4(const std::filesystem::path& path);
bool writeMp4WithAudio(const std::filesystem::path& path);

// mtime
void setFileMtime(const std::filesystem::path& path, long long epochSeconds);
long long fileMtimeSeconds(const std::filesystem::path& path);

// Кэш-файл в формате AudioCache: просто raw float, little-endian по платформе.
void writeRawFloatCache(const std::filesystem::path& cachePath,
                        const std::vector<float>& samples);

} // namespace reader::test
