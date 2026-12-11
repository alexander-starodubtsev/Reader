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

std::string avErr(int rc) {
    char buf[AV_ERROR_MAX_STRING_SIZE];
    av_strerror(rc, buf, sizeof(buf));
    return buf;
}

// ------------------------------------------------------------
//  Natural sort: "file2" < "file10", "01" ~ "1"
// ------------------------------------------------------------
int naturalCompare(const std::string& a, const std::string& b) {
    size_t i = 0;
    size_t j = 0;
    while (i < a.size() && j < b.size()) {
        unsigned char ca = static_cast<unsigned char>(a[i]);
        unsigned char cb = static_cast<unsigned char>(b[j]);
        bool da = std::isdigit(ca) != 0;
        bool db = std::isdigit(cb) != 0;
        if (da && db) {
            size_t i2 = i;
            size_t j2 = j;
            while (i2 < a.size() && (std::isdigit(static_cast<unsigned char>(a[i2])) != 0)) {
                ++i2;
            }
            while (j2 < b.size() && (std::isdigit(static_cast<unsigned char>(b[j2])) != 0)) {
                ++j2;
            }
            size_t is = i;
            size_t js = j;
            while (is + 1 < i2 && a[is] == '0') {
                ++is;
            }
            while (js + 1 < j2 && b[js] == '0') {
                ++js;
            }
            size_t la = i2 - is;
            size_t lb = j2 - js;
            if (la != lb) {
                return la < lb ? -1 : 1;
            }
            int c = std::memcmp(a.data() + is, b.data() + js, la);
            if (c != 0) {
                return c < 0 ? -1 : 1;
            }
            i = i2;
            j = j2;
        } else {
            unsigned char la = static_cast<unsigned char>(std::tolower(ca));
            unsigned char lb = static_cast<unsigned char>(std::tolower(cb));
            if (la != lb) {
                return la < lb ? -1 : 1;
            }
            ++i;
            ++j;
        }
    }
    if (i < a.size()) {
        return 1;
    }
    if (j < b.size()) {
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

    FormatCtx fc;
    int rc = avformat_open_input(&fc.ctx, absPath.c_str(), nullptr, nullptr);
    if (rc < 0) {
        logger->error("FFmpeg failed to open audio file: path='{}', error='{}'", absPath,
                      avErr(rc));

        throw std::runtime_error("AudioFilesBase: avformat_open_input('" + absPath +
                                 "') failed: " + avErr(rc));
    }

    rc = avformat_find_stream_info(fc.ctx, nullptr);
    if (rc < 0) {
        logger->error("FFmpeg failed to read stream information: path='{}', error='{}'", absPath,
                      avErr(rc));

        throw std::runtime_error("AudioFilesBase: avformat_find_stream_info('" + absPath +
                                 "') failed: " + avErr(rc));
    }

    ProbeInfo info;
    if (fc.ctx->duration != AV_NOPTS_VALUE && fc.ctx->duration > 0) {
        info.duration = static_cast<double>(fc.ctx->duration) / AV_TIME_BASE;
    }

    int audioIdx = av_find_best_stream(fc.ctx, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (audioIdx < 0) {
        for (unsigned k = 0; k < fc.ctx->nb_streams; ++k) {
            if (fc.ctx->streams[k]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) {
                audioIdx = static_cast<int>(k);
                break;
            }
        }
    }
    if (audioIdx < 0) {
        logger->error("No audio stream found in file: path='{}'", absPath);

        throw std::runtime_error("AudioFilesBase: no audio stream in '" + absPath + "'");
    }

    AVStream* st = fc.ctx->streams[audioIdx];
    AVCodecParameters* par = st->codecpar;
    info.sampleRate = par->sample_rate;
#if LIBAVUTIL_VERSION_INT >= AV_VERSION_INT(57, 28, 100)
    info.channels = par->ch_layout.nb_channels;
#else
    info.channels = par->channels;
#endif
    info.bitrate = par->bit_rate;
    if (const AVCodecDescriptor* d = avcodec_descriptor_get(par->codec_id)) {
        if (d->name != nullptr) {
            info.codec = d->name;
        }
    }

    auto readTag = [](AVDictionary* m, const char* k) -> std::string {
        if (m == nullptr) {
            return {};
        }
        AVDictionaryEntry* e = av_dict_get(m, k, nullptr, 0);
        return ((e != nullptr) && (e->value != nullptr)) ? std::string(e->value) : std::string{};
    };

    info.title = readTag(st->metadata, "title");
    if (info.title.empty()) {
        info.title = readTag(fc.ctx->metadata, "title");
    }

    std::string track = readTag(st->metadata, "track");
    if (track.empty()) {
        track = readTag(fc.ctx->metadata, "track");
    }
    if (!track.empty()) {
        info.trackNumber = std::atoi(track.c_str());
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
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    static const std::set<std::string> kExt = {
        ".mp3", ".m4a",  ".m4b", ".aac", ".flac", ".ogg", ".opus", ".wav", ".wma",  ".ape", ".aiff",
        ".aif", ".alac", ".mka", ".wv",  ".tta",  ".dsf", ".dff",  ".mp2", ".mpga", ".mp4"};
    return kExt.contains(ext);
}

int64_t toUnixSeconds(fs::file_time_type ft) {
    auto sctp = std::chrono::time_point_cast<std::chrono::seconds>(
        ft - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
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
    std::error_code ec;
    fs::path root(bookDir);
    auto end = fs::recursive_directory_iterator();
    for (auto it = fs::recursive_directory_iterator(
             root, fs::directory_options::skip_permission_denied, ec);
         it != end; it.increment(ec)) {
        if (ec) {
            ec.clear();
            continue;
        }

        if (it->path().filename() == ".book_cache") {
            if (it->is_directory(ec)) {
                it.disable_recursion_pending();
            }
            ec.clear();
            continue;
        }

        if (!it->is_regular_file(ec) || ec) {
            ec.clear();
            continue;
        }

        if (!hasAudioExtension(it->path().string())) {
            continue;
        }

        std::string rel = fs::relative(it->path(), root, ec).string();
        if (ec) {
            ec.clear();
            continue;
        }

        auto sz = static_cast<int64_t>(it->file_size(ec));
        if (ec) {
            ec.clear();
            continue;
        }

        auto ftime = fs::last_write_time(it->path(), ec);
        if (ec) {
            ec.clear();
            continue;
        }

        result[rel] = {sz, toUnixSeconds(ftime)};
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
        for (const auto& kv : dbMap) {
            if (disk.contains(kv.first) == 0u) {
                logger->debug("Removing missing audio file: '{}'", kv.first);

                *db << "DELETE FROM files WHERE rel_path = ?;" << kv.first;

                changed = true;
                ++removed;
            }
        }

        // Adding new files and updating modified files
        for (const auto& kv : disk) {
            const std::string& rel = kv.first;
            const DiskEntry& de = kv.second;

            auto it = dbMap.find(rel);

            bool isNew = (it == dbMap.end());

            bool need = isNew || it->second.first != de.size || it->second.second != de.mtime;

            if (!need) {
                continue;
            }

            logger->debug("{} audio file: '{}'", isNew ? "Adding" : "Updating", rel);

            ProbeInfo pi = probeAudio((fs::path(bookDir) / rel).string());

            if (isNew) {
                *db << "INSERT INTO files(rel_path, idx, duration, sample_rate, channels,"
                       " codec, bitrate, size, mtime, title)"
                       " VALUES(?, 0, ?, ?, ?, ?, ?, ?, ?, ?);"
                    << rel << pi.duration << pi.sampleRate << pi.channels << pi.codec << pi.bitrate
                    << de.size << de.mtime << pi.title;

                ++added;
            } else {
                *db << "UPDATE files SET duration=?, sample_rate=?, channels=?, codec=?,"
                       " bitrate=?, size=?, mtime=?, title=? WHERE rel_path=?;"
                    << pi.duration << pi.sampleRate << pi.channels << pi.codec << pi.bitrate
                    << de.size << de.mtime << pi.title << rel;

                ++updated;
            }

            changed = true;
        }

        // Reassigning indices based on natural sort order
        {
            std::vector<std::string> paths;

            *db << "SELECT rel_path FROM files;" >>
                [&](std::string rel) { paths.push_back(std::move(rel)); };

            std::sort(paths.begin(), paths.end(), [](const std::string& a, const std::string& b) {
                return naturalCompare(a, b) < 0;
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
    std::error_code ec;
    fs::path abs = fs::absolute(bookDir, ec);
    if (ec) {
        throw std::runtime_error("AudioFilesBase: cannot resolve '" + bookDir +
                                 "': " + ec.message());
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
    std::lock_guard lk(impl_->mtx);

    auto logger = Logging::Get();

    logger->info("Preparing AudioFilesBase: directory='{}'", impl_->bookDir);

    if (impl_->db) {
        logger->debug("Database already initialized, refreshing existing database");
        impl_->refreshLocked();
        return;
    }

    std::error_code ec;
    if (!fs::exists(impl_->bookDir, ec) || !fs::is_directory(impl_->bookDir, ec)) {
        throw std::runtime_error("AudioFilesBase: book directory does not exist: " +
                                 impl_->bookDir);
    }

    if (!fs::exists(impl_->cacheDir, ec)) {
        ec.clear();
        fs::create_directory(impl_->cacheDir, ec);
        if (ec) {
            throw std::runtime_error("AudioFilesBase: cannot create cache dir '" + impl_->cacheDir +
                                     "': " + ec.message());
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

    std::lock_guard lk(impl_->mtx);

    if (!impl_->db) {
        throw std::runtime_error("AudioFilesBase: prepare() not called");
    }

    logger->debug("Manual audio database refresh requested");

    bool changed = impl_->refreshLocked();

    logger->debug("Manual audio database refresh finished: changed={}", changed);

    return changed;
}

bool AudioFilesBase::isStale() const {
    std::lock_guard lk(impl_->mtx);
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
    for (auto& kv : disk) {
        auto it = dbMap.find(kv.first);
        if (it == dbMap.end()) {
            return true;
        }
        if (it->second.first != kv.second.size) {
            return true;
        }
        if (it->second.second != kv.second.mtime) {
            return true;
        }
    }
    return false;
}

// ============================================================
//  Reading metadata
// ============================================================
int AudioFilesBase::fileCount() const {
    std::lock_guard lk(impl_->mtx);
    if (!impl_->db) {
        throw std::runtime_error("AudioFilesBase: prepare() not called");
    }
    int count = 0;
    *impl_->db << "SELECT COUNT(*) FROM files;" >> count;
    return count;
}

FileInfo AudioFilesBase::getFile(int index) const {
    std::lock_guard lk(impl_->mtx);
    if (!impl_->db) {
        throw std::runtime_error("AudioFilesBase: prepare() not called");
    }

    FileInfo fi;
    bool found = false;
    *impl_->db << "SELECT id, rel_path, idx, duration, sample_rate, channels,"
                  " codec, bitrate, size, mtime, title"
                  " FROM files WHERE idx = ?;"
               << index >>
        [&](int64_t id, std::string rel, int idx, double dur, int sr, int ch, std::string codec,
            int64_t br, int64_t sz, int64_t mtime, std::string title) {
            fi.id = id;
            fi.relPath = std::move(rel);
            fi.index = idx;
            fi.duration = dur;
            fi.sampleRate = sr;
            fi.channels = ch;
            fi.codec = std::move(codec);
            fi.bitrate = br;
            fi.size = sz;
            fi.mtime = mtime;
            fi.title = std::move(title);
            found = true;
        };

    if (!found) {
        throw std::runtime_error("AudioFilesBase: file index " + std::to_string(index) +
                                 " not found");
    }
    return fi;
}

std::vector<FileInfo> AudioFilesBase::allFiles() const {
    std::lock_guard lk(impl_->mtx);
    if (!impl_->db) {
        throw std::runtime_error("AudioFilesBase: prepare() not called");
    }

    std::vector<FileInfo> out;
    *impl_->db << "SELECT id, rel_path, idx, duration, sample_rate, channels,"
                  " codec, bitrate, size, mtime, title"
                  " FROM files ORDER BY idx;" >>
        [&](int64_t id, std::string rel, int idx, double dur, int sr, int ch, std::string codec,
            int64_t br, int64_t sz, int64_t mtime, std::string title) {
            FileInfo fi;
            fi.id = id;
            fi.relPath = std::move(rel);
            fi.index = idx;
            fi.duration = dur;
            fi.sampleRate = sr;
            fi.channels = ch;
            fi.codec = std::move(codec);
            fi.bitrate = br;
            fi.size = sz;
            fi.mtime = mtime;
            fi.title = std::move(title);
            out.push_back(std::move(fi));
        };
    return out;
}

double AudioFilesBase::totalSeconds() const {
    std::lock_guard lk(impl_->mtx);
    if (!impl_->db) {
        throw std::runtime_error("AudioFilesBase: prepare() not called");
    }
    double total = 0.0;
    *impl_->db << "SELECT COALESCE(SUM(duration), 0.0) FROM files;" >> total;
    return total;
}

double AudioFilesBase::absoluteStartTime(int index) const {
    std::lock_guard lk(impl_->mtx);
    if (!impl_->db) {
        throw std::runtime_error("AudioFilesBase: prepare() not called");
    }
    double sum = 0.0;
    *impl_->db << "SELECT COALESCE(SUM(duration), 0.0) FROM files WHERE idx < ?;" << index >> sum;
    return sum;
}

std::pair<int, double> AudioFilesBase::locateByTime(double absSeconds) const {
    std::lock_guard lk(impl_->mtx);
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
    for (auto& r : rows) {
        total += r.second;
    }

    if (absSeconds <= 0.0) {
        return {rows.front().first, 0.0};
    }
    if (absSeconds >= total) {
        auto& last = rows.back();
        return {last.first, last.second};
    }

    double acc = 0.0;
    for (auto& r : rows) {
        if (absSeconds < acc + r.second) {
            return {r.first, absSeconds - acc};
        }
        acc += r.second;
    }
    auto& last = rows.back();
    return {last.first, last.second};
}

// ============================================================
// Saving progress and book-meta
// ============================================================
void AudioFilesBase::savePosition(const std::string& key, double seconds) {
    auto logger = Logging::Get();

    std::lock_guard lk(impl_->mtx);

    if (!impl_->db) {
        throw std::runtime_error("AudioFilesBase: prepare() not called");
    }

    std::string metaKey = "position:" + key;

    *impl_->db << "INSERT OR REPLACE INTO book_meta(key, value) VALUES(?, ?);" << metaKey
               << std::to_string(seconds);

    logger->debug("Playback position saved: key='{}', position={:.2f}s", key, seconds);
}

double AudioFilesBase::loadPosition(const std::string& key) const {
    std::lock_guard lk(impl_->mtx);
    if (!impl_->db) {
        throw std::runtime_error("AudioFilesBase: prepare() not called");
    }
    std::string metaKey = "position:" + key;
    std::optional<std::string> value;
    *impl_->db << "SELECT value FROM book_meta WHERE key = ?;" << metaKey >>
        [&](std::optional<std::string> v) { value = std::move(v); };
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
    std::lock_guard lk(impl_->mtx);
    if (!impl_->db) {
        throw std::runtime_error("AudioFilesBase: prepare() not called");
    }
    std::string result;
    *impl_->db << "SELECT value FROM book_meta WHERE key = ?;" << key >>
        [&](std::string v) { result = std::move(v); };
    return result;
}

void AudioFilesBase::setBookMeta(const std::string& key, const std::string& value) {
    auto logger = Logging::Get();

    std::lock_guard lk(impl_->mtx);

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
