#include "AudioFixtures.hpp"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <random>
#include <sstream>
#include <stdexcept>

namespace fs = std::filesystem;

namespace reader::test {

namespace {
fs::path makeUniqueTempDir() {
    std::mt19937_64 rng{std::random_device{}() ^
                        static_cast<std::uint64_t>(
                            std::chrono::high_resolution_clock::now().time_since_epoch().count())};
    for (int i = 0; i < 32; ++i) {
        std::ostringstream name;
        name << "reader_tests_" << std::hex << rng();
        auto candidate = fs::temp_directory_path() / name.str();
        std::error_code ec;
        if (fs::create_directory(candidate, ec) && !ec)
            return candidate;
    }
    throw std::runtime_error("Cannot create unique temp directory");
}
} // namespace

TempDirectory::TempDirectory() : path_(makeUniqueTempDir()) {}
TempDirectory::~TempDirectory() {
    std::error_code ec;
    fs::remove_all(path_, ec);
}
TempDirectory::TempDirectory(TempDirectory&& o) noexcept : path_(std::move(o.path_)) {
    o.path_.clear();
}
TempDirectory& TempDirectory::operator=(TempDirectory&& o) noexcept {
    if (this != &o) {
        std::error_code ec;
        fs::remove_all(path_, ec);
        path_ = std::move(o.path_);
        o.path_.clear();
    }
    return *this;
}
fs::path TempDirectory::file(const std::string& name) const { return path_ / name; }

namespace {
template <typename T> void writeLE(std::ofstream& f, T v) {
    f.write(reinterpret_cast<const char*>(&v), sizeof(T));
}

void writeWavPcm16(const fs::path& path, const std::vector<std::int16_t>& samples,
                   std::uint32_t sampleRate) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f)
        throw std::runtime_error("Cannot open WAV for write: " + path.string());
    const std::uint32_t dataSize = static_cast<std::uint32_t>(samples.size() * 2);
    const std::uint32_t chunkSize = 36 + dataSize;
    const std::uint16_t audioFormat = 1, channels = 1, bitsPerSample = 16;
    const std::uint32_t byteRate = sampleRate * channels * bitsPerSample / 8;
    const std::uint16_t blockAlign = channels * bitsPerSample / 8;
    f.write("RIFF", 4);
    writeLE(f, chunkSize);
    f.write("WAVE", 4);
    f.write("fmt ", 4);
    writeLE<std::uint32_t>(f, 16);
    writeLE(f, audioFormat);
    writeLE(f, channels);
    writeLE(f, sampleRate);
    writeLE(f, byteRate);
    writeLE(f, blockAlign);
    writeLE(f, bitsPerSample);
    f.write("data", 4);
    writeLE(f, dataSize);
    if (dataSize > 0)
        f.write(reinterpret_cast<const char*>(samples.data()), dataSize);
}
} // namespace

void writeSineWav(const fs::path& path, double seconds, int sampleRate, double freqHz) {
    if (seconds < 0.0)
        throw std::invalid_argument("seconds must be >= 0");
    const std::size_t n = static_cast<std::size_t>(seconds * sampleRate);
    std::vector<std::int16_t> s(n);
    const double twoPi = 2.0 * 3.14159265358979323846;
    for (std::size_t i = 0; i < n; ++i) {
        const double t = static_cast<double>(i) / sampleRate;
        s[i] = static_cast<std::int16_t>(0.4 * std::sin(twoPi * freqHz * t) * 32767.0);
    }
    writeWavPcm16(path, s, static_cast<std::uint32_t>(sampleRate));
}

void writeSilenceWav(const fs::path& path, double seconds, int sampleRate) {
    if (seconds < 0.0)
        throw std::invalid_argument("seconds must be >= 0");
    const std::size_t n = static_cast<std::size_t>(seconds * sampleRate);
    writeWavPcm16(path, std::vector<std::int16_t>(n, 0), static_cast<std::uint32_t>(sampleRate));
}

void writeGarbage(const fs::path& path, std::size_t bytes) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f)
        throw std::runtime_error("Cannot write garbage file");
    std::vector<char> buf(bytes);
    std::mt19937 rng{12345};
    for (auto& c : buf)
        c = static_cast<char>(rng() & 0xFF);
    f.write(buf.data(), static_cast<std::streamsize>(buf.size()));
}

namespace {
int runCommand(const std::string& cmd) {
#ifdef _WIN32
    return std::system((cmd + " > NUL 2>&1").c_str());
#else
    return std::system((cmd + " > /dev/null 2>&1").c_str());
#endif
}
std::string quotePath(const fs::path& p) { return "\"" + p.string() + "\""; }
} // namespace

bool ffmpegAvailable() {
    static const bool available = (runCommand("ffmpeg -version") == 0);
    return available;
}

bool convertWithFfmpeg(const fs::path& in, const fs::path& out, const std::string& extra) {
    if (!ffmpegAvailable())
        return false;
    std::string cmd = "ffmpeg -y -loglevel error -i " + quotePath(in) + " ";
    if (!extra.empty())
        cmd += extra + " ";
    cmd += quotePath(out);
    return runCommand(cmd) == 0 && fs::exists(out) && fs::file_size(out) > 0;
}

bool writeVideoOnlyMp4(const fs::path& path) {
    if (!ffmpegAvailable())
        return false;
    std::string cmd = "ffmpeg -y -loglevel error -f lavfi -i color=c=black:s=64x64:d=1 "
                      "-c:v libx264 -pix_fmt yuv420p " +
                      quotePath(path);
    return runCommand(cmd) == 0 && fs::exists(path);
}

bool writeMp4WithAudio(const fs::path& path) {
    if (!ffmpegAvailable())
        return false;
    std::string cmd = "ffmpeg -y -loglevel error -f lavfi -i color=c=black:s=64x64:d=1 "
                      "-f lavfi -i sine=frequency=440:duration=1 "
                      "-c:v libx264 -pix_fmt yuv420p -c:a aac " +
                      quotePath(path);
    return runCommand(cmd) == 0 && fs::exists(path);
}

void setFileMtime(const fs::path& path, long long epochSeconds) {
    const auto sys = std::chrono::system_clock::from_time_t(static_cast<std::time_t>(epochSeconds));
    const auto ft = std::chrono::time_point_cast<fs::file_time_type::duration>(
        sys - std::chrono::system_clock::now() + fs::file_time_type::clock::now());
    fs::last_write_time(path, ft);
}

long long fileMtimeSeconds(const fs::path& path) {
    const auto ft = fs::last_write_time(path);
    const auto sys = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
        ft - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
    return static_cast<long long>(std::chrono::system_clock::to_time_t(sys));
}

void writeRawFloatCache(const fs::path& cachePath, const std::vector<float>& samples) {
    std::error_code ec;
    fs::create_directories(cachePath.parent_path(), ec);
    std::ofstream f(cachePath, std::ios::binary | std::ios::trunc);
    if (!f)
        throw std::runtime_error("Cannot write cache: " + cachePath.string());
    if (!samples.empty()) {
        f.write(reinterpret_cast<const char*>(samples.data()),
                static_cast<std::streamsize>(samples.size() * sizeof(float)));
    }
}

} // namespace reader::test
