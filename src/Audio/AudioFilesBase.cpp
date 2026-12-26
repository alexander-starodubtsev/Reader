#include "reader/Audio/AudioFilesBase.hpp"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/channel_layout.h>
#include <libavutil/dict.h>
}

#include <sqlite_modern_cpp.h>

#include "reader/Logging/logging.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace fs = std::filesystem;
using namespace sqlite;

namespace {

// ------------------------------------------------------------
// RAII for AVFormatContext + error utilities
// ------------------------------------------------------------
struct FormatCtx {
    AVFormatContext* ctx = nullptr;
    FormatCtx() = default;
    ~FormatCtx() {
        if (ctx != nullptr) {
            avformat_close_input(&ctx);
        }
    }
    FormatCtx(const FormatCtx&) = delete;
    FormatCtx& operator=(const FormatCtx&) = delete;
};

std::string avErr(int errorCode) {
    char buf[AV_ERROR_MAX_STRING_SIZE];
    av_strerror(errorCode, buf, sizeof(buf));
    return buf;
}

bool isDigitAt(const std::string& text, size_t pos) {
    return std::isdigit(static_cast<unsigned char>(text[pos])) != 0;
}

size_t digitRunEnd(const std::string& text, size_t pos) {
    while (pos < text.size() && isDigitAt(text, pos)) {
        ++pos;
    }
    return pos;
}

// Skip leading zeros, but keep at least one digit ("000" → "0").
size_t skipLeadingZeros(const std::string& text, size_t begin, size_t end) {
    while (begin + 1 < end && text[begin] == '0') {
        ++begin;
    }
    return begin;
}

// Compare two digit runs starting at `lhsPos` / `rhsPos` and advance both
// past the runs. Returns <0, 0, >0.
int compareNumericRuns(const std::string& lhs, size_t& lhsPos, const std::string& rhs,
                       size_t& rhsPos) {
    const size_t lhsEnd = digitRunEnd(lhs, lhsPos);
    const size_t rhsEnd = digitRunEnd(rhs, rhsPos);

    const size_t lhsStart = skipLeadingZeros(lhs, lhsPos, lhsEnd);
    const size_t rhsStart = skipLeadingZeros(rhs, rhsPos, rhsEnd);

    const size_t lhsLen = lhsEnd - lhsStart;
    const size_t rhsLen = rhsEnd - rhsStart;

    lhsPos = lhsEnd;
    rhsPos = rhsEnd;

    if (lhsLen != rhsLen) {
        return lhsLen < rhsLen ? -1 : 1;
    }
    const int cmp = std::memcmp(lhs.data() + lhsStart, rhs.data() + rhsStart, lhsLen);
    if (cmp < 0) {
        return -1;
    }
    if (cmp > 0) {
        return 1;
    }
    return 0;
}

// Compare one case-insensitive character and advance both cursors on a match.
int compareCharsAndAdvance(const std::string& lhs, size_t& lhsPos, const std::string& rhs,
                           size_t& rhsPos) {
    const unsigned char lhsLower =
        static_cast<unsigned char>(std::tolower(static_cast<unsigned char>(lhs[lhsPos])));
    const unsigned char rhsLower =
        static_cast<unsigned char>(std::tolower(static_cast<unsigned char>(rhs[rhsPos])));

    if (lhsLower != rhsLower) {
        return lhsLower < rhsLower ? -1 : 1;
    }
    ++lhsPos;
    ++rhsPos;
    return 0;
}

// ------------------------------------------------------------
//  Natural sort: "file2" < "file10", "01" ~ "1"
// ------------------------------------------------------------
int naturalCompare(const std::string& lhs, const std::string& rhs) {
    size_t lhsPos = 0;
    size_t rhsPos = 0;

    while (lhsPos < lhs.size() && rhsPos < rhs.size()) {
        const bool bothDigits = isDigitAt(lhs, lhsPos) && isDigitAt(rhs, rhsPos);

        const int cmp = bothDigits ? compareNumericRuns(lhs, lhsPos, rhs, rhsPos)
                                   : compareCharsAndAdvance(lhs, lhsPos, rhs, rhsPos);

        if (cmp != 0) {
            return cmp;
        }
    }

    if (lhsPos < lhs.size()) {
        return 1;
    }
    if (rhsPos < rhs.size()) {
        return -1;
    }
    return 0;
}

// ------------------------------------------------------------
// Probing a single file using FFmpeg
// ------------------------------------------------------------
struct ProbeInfo {
    double duration = 0.0;
    int sampleRate = 0;
    int channels = 0;
    std::string codec;
    int64_t bitrate = 0;
    std::string title;
    int trackNumber = -1;
};

ProbeInfo probeAudio(const std::string& absPath) {
    auto logger = Logging::Get();

    logger->debug("Probing audio file: path='{}'", absPath);

    FormatCtx formatContext;
    int resultCode = avformat_open_input(&formatContext.ctx, absPath.c_str(), nullptr, nullptr);
    if (resultCode < 0) {
        logger->error("FFmpeg failed to open audio file: path='{}', error='{}'", absPath,
                      avErr(resultCode));

        throw std::runtime_error("AudioFilesBase: avformat_open_input('" + absPath +
                                 "') failed: " + avErr(resultCode));
    }

    resultCode = avformat_find_stream_info(formatContext.ctx, nullptr);
    if (resultCode < 0) {
        logger->error("FFmpeg failed to read stream information: path='{}', error='{}'", absPath,
                      avErr(resultCode));

        throw std::runtime_error("AudioFilesBase: avformat_find_stream_info('" + absPath +
                                 "') failed: " + avErr(resultCode));
    }

    ProbeInfo info;
    if (formatContext.ctx->duration != AV_NOPTS_VALUE && formatContext.ctx->duration > 0) {
        info.duration = static_cast<double>(formatContext.ctx->duration) / AV_TIME_BASE;
    }

    int audioIdx = av_find_best_stream(formatContext.ctx, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (audioIdx < 0) {
        for (unsigned k = 0; k < formatContext.ctx->nb_streams; ++k) {
            if (formatContext.ctx->streams[k]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) {
                audioIdx = static_cast<int>(k);
                break;
            }
        }
    }
    if (audioIdx < 0) {
        logger->error("No audio stream found in file: path='{}'", absPath);

        throw std::runtime_error("AudioFilesBase: no audio stream in '" + absPath + "'");
    }

    AVStream* audioStream = formatContext.ctx->streams[audioIdx];
    AVCodecParameters* par = audioStream->codecpar;
    info.sampleRate = par->sample_rate;
#if LIBAVUTIL_VERSION_INT >= AV_VERSION_INT(57, 28, 100)
    info.channels = par->ch_layout.nb_channels;
#else
    info.channels = par->channels;
#endif
    info.bitrate = par->bit_rate;
    if (const AVCodecDescriptor* codecDescriptor = avcodec_descriptor_get(par->codec_id)) {
        if (codecDescriptor->name != nullptr) {
            info.codec = codecDescriptor->name;
        }
    }

    auto readTag = [](AVDictionary* metadata, const char* key) -> std::string {
        if (metadata == nullptr) {
            return {};
        }
        AVDictionaryEntry* entry = av_dict_get(metadata, key, nullptr, 0);
        return ((entry != nullptr) && (entry->value != nullptr)) ? std::string(entry->value)
                                                                 : std::string{};
    };

    info.title = readTag(audioStream->metadata, "title");
    if (info.title.empty()) {
        info.title = readTag(formatContext.ctx->metadata, "title");
    }

    std::string track = readTag(audioStream->metadata, "track");
    if (track.empty()) {
        track = readTag(formatContext.ctx->metadata, "track");
    }
    if (!track.empty()) {
        char* end = nullptr;

        // NOLINTNEXTLINE(readability-magic-numbers)
        long trackNumber = std::strtol(track.c_str(), &end, 10);

        if (end != track.c_str()) {
            info.trackNumber = static_cast<int>(trackNumber);
        }
    }

    logger->debug("Audio probe completed: path='{}', codec='{}', "
                  "duration={:.2f}s, sample_rate={}, channels={}, bitrate={}",
                  absPath, info.codec, info.duration, info.sampleRate, info.channels, info.bitrate);

    return info;
}

// ------------------------------------------------------------
// Scanning the book folder
// ------------------------------------------------------------
bool hasAudioExtension(const std::string& path) {
    std::string ext = fs::path(path).extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char chr) { return static_cast<char>(std::tolower(chr)); });
    static const std::set<std::string> kExt = {
        ".mp3", ".m4a",  ".m4b", ".aac", ".flac", ".ogg", ".opus", ".wav", ".wma",  ".ape", ".aiff",
        ".aif", ".alac", ".mka", ".wv",  ".tta",  ".dsf", ".dff",  ".mp2", ".mpga", ".mp4",
    };
    return kExt.contains(ext);
}

int64_t toUnixSeconds(fs::file_time_type fileTime) {
    auto sctp = std::chrono::time_point_cast<std::chrono::seconds>(
        fileTime - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
    return static_cast<int64_t>(sctp.time_since_epoch().count());
}

struct DiskEntry {
    int64_t size = 0;
    int64_t mtime = 0;
};

std::map<std::string, DiskEntry> scanDisk(const std::string& bookDir) {
    auto logger = Logging::Get();
    logger->debug("Scanning audio directory: '{}'", bookDir);

    std::map<std::string, DiskEntry> result;
    std::error_code errorCode;
    fs::path root(bookDir);
    auto end = fs::recursive_directory_iterator();
    for (auto it = fs::recursive_directory_iterator(
             root, fs::directory_options::skip_permission_denied, errorCode);
         it != end; it.increment(errorCode)) {
        if (errorCode) {
            errorCode.clear();
            continue;
        }

        if (it->path().filename() == ".book_cache") {
            if (it->is_directory(errorCode)) {
                it.disable_recursion_pending();
            }
            errorCode.clear();
            continue;
        }

        if (!it->is_regular_file(errorCode) || errorCode) {
            errorCode.clear();
            continue;
        }

        if (!hasAudioExtension(it->path().string())) {
            continue;
        }

        std::string rel = fs::relative(it->path(), root, errorCode).string();
        if (errorCode) {
            errorCode.clear();
            continue;
        }

        auto fileSize = static_cast<int64_t>(it->file_size(errorCode));
        if (errorCode) {
            errorCode.clear();
            continue;
        }

        auto ftime = fs::last_write_time(it->path(), errorCode);
        if (errorCode) {
            errorCode.clear();
            continue;
        }

        result[rel] = {fileSize, toUnixSeconds(ftime)};
    }

    logger->info("Audio directory scan completed: directory='{}', files_found={}", bookDir,
                 result.size());
    return result;
}

// ------------------------------------------------------------
// Database schema
// ------------------------------------------------------------
const char* kSchemaStmts[] = {
    "CREATE TABLE IF NOT EXISTS files ("
    "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
    "  rel_path TEXT NOT NULL UNIQUE,"
    "  idx INTEGER NOT NULL,"
    "  duration REAL NOT NULL,"
    "  sample_rate INTEGER NOT NULL,"
    "  channels INTEGER NOT NULL,"
    "  codec TEXT NOT NULL,"
    "  bitrate INTEGER NOT NULL,"
    "  size INTEGER NOT NULL,"
    "  mtime INTEGER NOT NULL,"
    "  title TEXT NOT NULL DEFAULT ''"
    ");",
    "CREATE INDEX IF NOT EXISTS files_idx ON files(idx);",
    "CREATE TABLE IF NOT EXISTS book_meta ("
    "  key TEXT PRIMARY KEY,"
    "  value TEXT NOT NULL"
    ");",
};

} // anonymous namespace

// ============================================================
//  Impl
// ============================================================
struct AudioFilesBase::Impl {
    std::string bookDir;
    std::string cacheDir;
    std::unique_ptr<sqlite::database> db;
    mutable std::mutex mtx;

    ~Impl() = default;

    // Requires that mtx has already been acquired
    bool refreshLocked();
};

bool AudioFilesBase::Impl::refreshLocked() {
    auto logger = Logging::Get();
    auto startTime = std::chrono::steady_clock::now();

    logger->info("Audio database refresh started: directory='{}'", bookDir);

    auto disk = scanDisk(bookDir);

    std::map<std::string, std::pair<int64_t, int64_t>> dbMap;

    *db << "SELECT rel_path, size, mtime FROM files;" >>
        [&](std::string rel, int64_t size, int64_t mtime) {
            dbMap[std::move(rel)] = {size, mtime};
        };

    logger->debug("Synchronization state: disk_files={}, db_files={}", disk.size(), dbMap.size());

    bool changed = false;

    int added = 0;
    int updated = 0;
    int removed = 0;

    bool transactionStarted = false;

    try {
        *db << "BEGIN IMMEDIATE;";
        transactionStarted = true;

        logger->debug("Database transaction started");

        // Deleting missing files
        for (const auto& entry : dbMap) {
            if (!disk.contains(entry.first)) {
                logger->debug("Removing missing audio file: '{}'", entry.first);

                *db << "DELETE FROM files WHERE rel_path = ?;" << entry.first;

                changed = true;
                ++removed;
            }
        }

        // Adding new files and updating modified files
        for (const auto& entry : disk) {
            const std::string& relativePath = entry.first;
            const DiskEntry& diskEntry = entry.second;

            auto dbIterator = dbMap.find(relativePath);

            bool isNew = (dbIterator == dbMap.end());

            bool need = isNew || dbIterator->second.first != diskEntry.size ||
                        dbIterator->second.second != diskEntry.mtime;

            if (!need) {
                continue;
            }

            logger->debug("{} audio file: '{}'", isNew ? "Adding" : "Updating", relativePath);

            ProbeInfo probeInfo = probeAudio((fs::path(bookDir) / relativePath).string());

            if (isNew) {
                *db << "INSERT INTO files(rel_path, idx, duration, sample_rate, channels,"
                       " codec, bitrate, size, mtime, title)"
                       " VALUES(?, 0, ?, ?, ?, ?, ?, ?, ?, ?);"
                    << relativePath << probeInfo.duration << probeInfo.sampleRate
                    << probeInfo.channels << probeInfo.codec << probeInfo.bitrate << diskEntry.size
                    << diskEntry.mtime << probeInfo.title;

                ++added;
            } else {
                *db << "UPDATE files SET duration=?, sample_rate=?, channels=?, codec=?,"
                       " bitrate=?, size=?, mtime=?, title=? WHERE rel_path=?;"
                    << probeInfo.duration << probeInfo.sampleRate << probeInfo.channels
                    << probeInfo.codec << probeInfo.bitrate << diskEntry.size << diskEntry.mtime
                    << probeInfo.title << relativePath;

                ++updated;
            }

            changed = true;
        }

        // Reassigning indices based on natural sort order
        {
            std::vector<std::string> paths;

            *db << "SELECT rel_path FROM files;" >>
                [&](std::string rel) { paths.push_back(std::move(rel)); };

            std::sort(paths.begin(), paths.end(),
                      [](const std::string& lhsPath, const std::string& rhsPath) {
                          return naturalCompare(lhsPath, rhsPath) < 0;
                      });

            for (size_t k = 0; k < paths.size(); ++k) {
                *db << "UPDATE files SET idx=? WHERE rel_path=?;" << static_cast<int>(k)
                    << paths[k];
            }
        }

        *db << "COMMIT;";
        transactionStarted = false;

        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now() - startTime)
                           .count();

        logger->info("Audio database refresh completed: "
                     "added={}, updated={}, removed={}, total={}, "
                     "changed={}, duration={}ms",
                     added, updated, removed, disk.size(), changed, elapsed);
    } catch (const std::exception& e) {
        logger->error("Audio database refresh failed: {}", e.what());

        if (transactionStarted) {
            try {
                *db << "ROLLBACK;";

                logger->warn("Database transaction rolled back");
            } catch (const std::exception& rollbackError) {
                logger->critical("Database rollback failed: {}", rollbackError.what());
            }
        }

        throw;
    } catch (...) {
        logger->critical("Audio database refresh failed with unknown exception");

        if (transactionStarted) {
            try {
                *db << "ROLLBACK;";
                logger->warn("Database transaction rolled back");
            } catch (...) {
                logger->critical("Database rollback failed with unknown exception");
            }
        }
        throw;
    }

    return changed;
}

// ============================================================
//  AudioFilesBase: ctor / dtor / moves
// ============================================================
AudioFilesBase::AudioFilesBase(const std::string& bookDir) : impl_(std::make_unique<Impl>()) {
    if (bookDir.empty()) {
        throw std::runtime_error("AudioFilesBase: empty bookDir");
    }
    std::error_code errorCode;
    fs::path abs = fs::absolute(bookDir, errorCode);
    if (errorCode) {
        throw std::runtime_error("AudioFilesBase: cannot resolve '" + bookDir +
                                 "': " + errorCode.message());
    }

    std::string normalized = abs.lexically_normal().string();
    // lexically_normal() preserves a trailing separator. Strip it so that
    // bookDir() is canonical regardless of how the caller spelled the path
    // ("/x", "/x/", "/x/./" all become "/x"). Preserve the root "/" case.
    while (normalized.size() > 1 && (normalized.back() == '/' || normalized.back() == '\\')) {
        normalized.pop_back();
    }
    impl_->bookDir = std::move(normalized);
    impl_->cacheDir = (fs::path(impl_->bookDir) / ".book_cache").string();
}

AudioFilesBase::~AudioFilesBase() = default;
AudioFilesBase::AudioFilesBase(AudioFilesBase&&) noexcept = default;
AudioFilesBase& AudioFilesBase::operator=(AudioFilesBase&&) noexcept = default;

// ============================================================
//  prepare / refresh / isStale
// ============================================================
void AudioFilesBase::prepare() {
    std::lock_guard lockGuard(impl_->mtx);

    auto logger = Logging::Get();

    logger->info("Preparing AudioFilesBase: directory='{}'", impl_->bookDir);

    if (impl_->db) {
        logger->debug("Database already initialized, refreshing existing database");
        impl_->refreshLocked();
        return;
    }

    std::error_code errorCode;
    if (!fs::exists(impl_->bookDir, errorCode) || !fs::is_directory(impl_->bookDir, errorCode)) {
        throw std::runtime_error("AudioFilesBase: book directory does not exist: " +
                                 impl_->bookDir);
    }

    if (!fs::exists(impl_->cacheDir, errorCode)) {
        errorCode.clear();
        fs::create_directory(impl_->cacheDir, errorCode);
        if (errorCode) {
            throw std::runtime_error("AudioFilesBase: cannot create cache dir '" + impl_->cacheDir +
                                     "': " + errorCode.message());
        }
    }

    std::string dbPath = (fs::path(impl_->cacheDir) / "meta.db").string();
    logger->debug("Opening audio database: '{}'", dbPath);

    try {
        sqlite_config config;
        config.flags = sqlite::OpenFlags::READWRITE | sqlite::OpenFlags::CREATE;
        impl_->db = std::make_unique<sqlite::database>(dbPath, config);

        // journal_mode returns a single row — it needs to be consumed
        {
            std::string mode;
            *impl_->db << "PRAGMA journal_mode=WAL;" >> mode;
        }
        // synchronous and foreign_keys do not return any rows
        *impl_->db << "PRAGMA synchronous=NORMAL;";
        *impl_->db << "PRAGMA foreign_keys=ON;";
        *impl_->db << "PRAGMA busy_timeout=5000;";

        // One statement at a time
        for (const char* sql : kSchemaStmts) {
            *impl_->db << sql;
        }
    } catch (const sqlite::sqlite_exception& e) {
        logger->error("Failed to initialize audio database: path='{}', error='{}'", dbPath,
                      e.what());

        throw std::runtime_error("AudioFilesBase: failed to open/init database '" + dbPath +
                                 "': " + e.what());
    }

    impl_->refreshLocked();

    logger->info("AudioFilesBase preparation completed: directory='{}'", impl_->bookDir);
}

bool AudioFilesBase::refresh() {
    auto logger = Logging::Get();

    std::lock_guard lockGuard(impl_->mtx);

    if (!impl_->db) {
        throw std::runtime_error("AudioFilesBase: prepare() not called");
    }

    logger->debug("Manual audio database refresh requested");

    bool changed = impl_->refreshLocked();

    logger->debug("Manual audio database refresh finished: changed={}", changed);

    return changed;
}

bool AudioFilesBase::isStale() const {
    std::lock_guard lockGuard(impl_->mtx);
    if (!impl_->db) {
        return true;
    }

    auto disk = scanDisk(impl_->bookDir);

    std::map<std::string, std::pair<int64_t, int64_t>> dbMap;
    *impl_->db << "SELECT rel_path, size, mtime FROM files;" >>
        [&](std::string rel, int64_t size, int64_t mtime) {
            dbMap[std::move(rel)] = {size, mtime};
        };

    if (disk.size() != dbMap.size()) {
        return true;
    }
    for (auto& entry : disk) {
        auto dbIterator = dbMap.find(entry.first);
        if (dbIterator == dbMap.end()) {
            return true;
        }
        if (dbIterator->second.first != entry.second.size) {
            return true;
        }
        if (dbIterator->second.second != entry.second.mtime) {
            return true;
        }
    }
    return false;
}

// ============================================================
//  Reading metadata
// ============================================================
int AudioFilesBase::fileCount() const {
    std::lock_guard lockGuard(impl_->mtx);
    if (!impl_->db) {
        throw std::runtime_error("AudioFilesBase: prepare() not called");
    }
    int count = 0;
    *impl_->db << "SELECT COUNT(*) FROM files;" >> count;
    return count;
}

FileInfo AudioFilesBase::getFile(int index) const {
    std::lock_guard lockGuard(impl_->mtx);
    if (!impl_->db) {
        throw std::runtime_error("AudioFilesBase: prepare() not called");
    }

    FileInfo fileInfo;
    bool found = false;
    *impl_->db << "SELECT id, rel_path, idx, duration, sample_rate, channels,"
                  " codec, bitrate, size, mtime, title"
                  " FROM files WHERE idx = ?;"
               << index >>

        // NOLINTBEGIN(bugprone-easily-swappable-parameters)
        [&](int64_t fileId, std::string relativePath, int trackIndex, double duration,
            int sampleRate, int channelCount, std::string codec, int64_t bitRate, int64_t fileSize,
            int64_t modificationTime, std::string title) {
            fileInfo.id = fileId;
            fileInfo.relPath = std::move(relativePath);
            fileInfo.index = trackIndex;
            fileInfo.duration = duration;
            fileInfo.sampleRate = sampleRate;
            fileInfo.channels = channelCount;
            fileInfo.codec = std::move(codec);
            fileInfo.bitrate = bitRate;
            fileInfo.size = fileSize;
            fileInfo.mtime = modificationTime;
            fileInfo.title = std::move(title);
            found = true;
        };
    // NOLINTEND(bugprone-easily-swappable-parameters)

    if (!found) {
        throw std::runtime_error("AudioFilesBase: file index " + std::to_string(index) +
                                 " not found");
    }
    return fileInfo;
}

std::vector<FileInfo> AudioFilesBase::allFiles() const {
    std::lock_guard lockGuard(impl_->mtx);
    if (!impl_->db) {
        throw std::runtime_error("AudioFilesBase: prepare() not called");
    }

    std::vector<FileInfo> out;
    *impl_->db << "SELECT id, rel_path, idx, duration, sample_rate, channels,"
                  " codec, bitrate, size, mtime, title"
                  " FROM files ORDER BY idx;" >>
        // NOLINTBEGIN(bugprone-easily-swappable-parameters)
        [&](int64_t fileId, std::string relativePath, int trackIndex, double duration,
            int sampleRate, int channelCount, std::string codec, int64_t bitRate, int64_t fileSize,
            int64_t modificationTime, std::string title) {
            FileInfo fileInfo;
            fileInfo.id = fileId;
            fileInfo.relPath = std::move(relativePath);
            fileInfo.index = trackIndex;
            fileInfo.duration = duration;
            fileInfo.sampleRate = sampleRate;
            fileInfo.channels = channelCount;
            fileInfo.codec = std::move(codec);
            fileInfo.bitrate = bitRate;
            fileInfo.size = fileSize;
            fileInfo.mtime = modificationTime;
            fileInfo.title = std::move(title);
            out.push_back(std::move(fileInfo));
        };
    // NOLINTEND(bugprone-easily-swappable-parameters)

    return out;
}

double AudioFilesBase::totalSeconds() const {
    std::lock_guard lockGuard(impl_->mtx);
    if (!impl_->db) {
        throw std::runtime_error("AudioFilesBase: prepare() not called");
    }
    double total = 0.0;
    *impl_->db << "SELECT COALESCE(SUM(duration), 0.0) FROM files;" >> total;
    return total;
}

double AudioFilesBase::absoluteStartTime(int index) const {
    std::lock_guard lockGuard(impl_->mtx);
    if (!impl_->db) {
        throw std::runtime_error("AudioFilesBase: prepare() not called");
    }
    double sum = 0.0;
    *impl_->db << "SELECT COALESCE(SUM(duration), 0.0) FROM files WHERE idx < ?;" << index >> sum;
    return sum;
}

std::pair<int, double> AudioFilesBase::locateByTime(double absSeconds) const {
    std::lock_guard lockGuard(impl_->mtx);
    if (!impl_->db) {
        throw std::runtime_error("AudioFilesBase: prepare() not called");
    }

    std::vector<std::pair<int, double>> rows;
    *impl_->db << "SELECT idx, duration FROM files ORDER BY idx;" >>
        [&](int idx, double dur) { rows.emplace_back(idx, dur); };

    if (rows.empty()) {
        return {-1, 0.0};
    }

    double total = 0.0;
    for (auto& row : rows) {
        total += row.second;
    }

    if (absSeconds <= 0.0) {
        return {rows.front().first, 0.0};
    }
    if (absSeconds >= total) {
        auto& last = rows.back();
        return {last.first, last.second};
    }

    double acc = 0.0;
    for (auto& row : rows) {
        if (absSeconds < acc + row.second) {
            return {row.first, absSeconds - acc};
        }
        acc += row.second;
    }
    auto& last = rows.back();
    return {last.first, last.second};
}

// ============================================================
// Saving progress and book-meta
// ============================================================
void AudioFilesBase::savePosition(const std::string& key, double seconds) {
    auto logger = Logging::Get();

    std::lock_guard lockGuard(impl_->mtx);

    if (!impl_->db) {
        throw std::runtime_error("AudioFilesBase: prepare() not called");
    }

    std::string metaKey = "position:" + key;

    *impl_->db << "INSERT OR REPLACE INTO book_meta(key, value) VALUES(?, ?);" << metaKey
               << std::to_string(seconds);

    logger->debug("Playback position saved: key='{}', position={:.2f}s", key, seconds);
}

double AudioFilesBase::loadPosition(const std::string& key) const {
    std::lock_guard lockGuard(impl_->mtx);
    if (!impl_->db) {
        throw std::runtime_error("AudioFilesBase: prepare() not called");
    }
    std::string metaKey = "position:" + key;
    std::optional<std::string> value;
    *impl_->db << "SELECT value FROM book_meta WHERE key = ?;" << metaKey >>
        [&](std::optional<std::string> valueResult) { value = std::move(valueResult); };
    if (!value.has_value()) {
        return 0.0;
    }
    try {
        return std::stod(*value);
    } catch (...) {
        return 0.0;
    }
}

std::string AudioFilesBase::bookMeta(const std::string& key) const {
    std::lock_guard lockGuard(impl_->mtx);
    if (!impl_->db) {
        throw std::runtime_error("AudioFilesBase: prepare() not called");
    }
    std::string result;
    *impl_->db << "SELECT value FROM book_meta WHERE key = ?;" << key >>
        [&](std::string valueResult) { result = std::move(valueResult); };
    return result;
}

void AudioFilesBase::setBookMeta(const std::string& key, const std::string& value) {
    auto logger = Logging::Get();

    std::lock_guard lockGuard(impl_->mtx);

    if (!impl_->db) {
        throw std::runtime_error("AudioFilesBase: prepare() not called");
    }

    *impl_->db << "INSERT OR REPLACE INTO book_meta(key, value) VALUES(?, ?);" << key << value;

    logger->debug("Book metadata updated: key='{}'", key);
}

// ============================================================
//  Service / Administrative
// ============================================================
const std::string& AudioFilesBase::bookDir() const { return impl_->bookDir; }
const std::string& AudioFilesBase::cacheDir() const { return impl_->cacheDir; }
