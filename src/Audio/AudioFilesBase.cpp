#include "reader/Audio/AudioFilesBase.hpp"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/channel_layout.h>
#include <libavutil/dict.h>
}

#include <sqlite3.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <map>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

namespace {

// ------------------------------------------------------------
//  RAII для sqlite3_stmt
// ------------------------------------------------------------
struct Stmt {
    sqlite3_stmt* s = nullptr;
    Stmt() = default;
    ~Stmt() {
        if (s)
            sqlite3_finalize(s);
    }
    Stmt(const Stmt&) = delete;
    Stmt& operator=(const Stmt&) = delete;
    Stmt(Stmt&& o) noexcept : s(o.s) { o.s = nullptr; }
    Stmt& operator=(Stmt&& o) noexcept {
        if (this != &o) {
            if (s)
                sqlite3_finalize(s);
            s = o.s;
            o.s = nullptr;
        }
        return *this;
    }
};

Stmt prepareStmt(sqlite3* db, const std::string& sql) {
    Stmt st;
    int rc = sqlite3_prepare_v2(db, sql.c_str(), -1, &st.s, nullptr);
    if (rc != SQLITE_OK) {
        throw std::runtime_error("AudioFilesBase: sqlite3_prepare_v2 failed (" +
                                 std::string(sqlite3_errmsg(db)) + "); SQL: " + sql);
    }
    return st;
}

void exec(sqlite3* db, const std::string& sql) {
    char* err = nullptr;
    int rc = sqlite3_exec(db, sql.c_str(), nullptr, nullptr, &err);
    if (rc != SQLITE_OK) {
        std::string msg = "AudioFilesBase: sqlite3_exec failed: ";
        msg += err ? err : sqlite3_errmsg(db);
        if (err)
            sqlite3_free(err);
        msg += "; SQL: " + sql;
        throw std::runtime_error(msg);
    }
}

// ------------------------------------------------------------
//  RAII для AVFormatContext + утилиты ошибок
// ------------------------------------------------------------
struct FormatCtx {
    AVFormatContext* ctx = nullptr;
    FormatCtx() = default;
    ~FormatCtx() {
        if (ctx)
            avformat_close_input(&ctx);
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
    size_t i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        unsigned char ca = static_cast<unsigned char>(a[i]);
        unsigned char cb = static_cast<unsigned char>(b[j]);
        bool da = std::isdigit(ca) != 0;
        bool db = std::isdigit(cb) != 0;
        if (da && db) {
            size_t i2 = i, j2 = j;
            while (i2 < a.size() && std::isdigit(static_cast<unsigned char>(a[i2])))
                ++i2;
            while (j2 < b.size() && std::isdigit(static_cast<unsigned char>(b[j2])))
                ++j2;
            size_t is = i, js = j;
            while (is + 1 < i2 && a[is] == '0')
                ++is;
            while (js + 1 < j2 && b[js] == '0')
                ++js;
            size_t la = i2 - is, lb = j2 - js;
            if (la != lb)
                return la < lb ? -1 : 1;
            int c = std::memcmp(a.data() + is, b.data() + js, la);
            if (c != 0)
                return c < 0 ? -1 : 1;
            i = i2;
            j = j2;
        } else {
            unsigned char la = static_cast<unsigned char>(std::tolower(ca));
            unsigned char lb = static_cast<unsigned char>(std::tolower(cb));
            if (la != lb)
                return la < lb ? -1 : 1;
            ++i;
            ++j;
        }
    }
    if (i < a.size())
        return 1;
    if (j < b.size())
        return -1;
    return 0;
}

// ------------------------------------------------------------
//  Зондирование одного файла через FFmpeg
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
    FormatCtx fc;
    int rc = avformat_open_input(&fc.ctx, absPath.c_str(), nullptr, nullptr);
    if (rc < 0) {
        throw std::runtime_error("AudioFilesBase: avformat_open_input('" + absPath +
                                 "') failed: " + avErr(rc));
    }
    rc = avformat_find_stream_info(fc.ctx, nullptr);
    if (rc < 0) {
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
        if (d->name)
            info.codec = d->name;
    }

    auto readTag = [](AVDictionary* m, const char* k) -> std::string {
        if (!m)
            return {};
        AVDictionaryEntry* e = av_dict_get(m, k, nullptr, 0);
        return (e && e->value) ? std::string(e->value) : std::string{};
    };

    info.title = readTag(st->metadata, "title");
    if (info.title.empty())
        info.title = readTag(fc.ctx->metadata, "title");

    std::string track = readTag(st->metadata, "track");
    if (track.empty())
        track = readTag(fc.ctx->metadata, "track");
    if (!track.empty())
        info.trackNumber = std::atoi(track.c_str());

    return info;
}

// ------------------------------------------------------------
//  Сканирование папки книги
// ------------------------------------------------------------
bool hasAudioExtension(const std::string& path) {
    std::string ext = fs::path(path).extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    static const std::set<std::string> kExt = {
        ".mp3", ".m4a",  ".m4b", ".aac", ".flac", ".ogg", ".opus", ".wav", ".wma",  ".ape", ".aiff",
        ".aif", ".alac", ".mka", ".wv",  ".tta",  ".dsf", ".dff",  ".mp2", ".mpga", ".mp4"};
    return kExt.count(ext) != 0;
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
        if (!it->is_regular_file(ec) || ec) {
            ec.clear();
            continue;
        }

        if (it->path().filename() == ".book_cache") {
            if (it->is_directory(ec))
                it.disable_recursion_pending();
            ec.clear();
            continue;
        }

        if (!hasAudioExtension(it->path().string()))
            continue;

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
    return result;
}

// ------------------------------------------------------------
//  Схема БД
// ------------------------------------------------------------
const char* kSchemaSql = "CREATE TABLE IF NOT EXISTS files ("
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
                         ");"
                         "CREATE INDEX IF NOT EXISTS files_idx ON files(idx);"
                         "CREATE TABLE IF NOT EXISTS book_meta ("
                         "  key TEXT PRIMARY KEY,"
                         "  value TEXT NOT NULL"
                         ");";

sqlite3* dbOrThrow(sqlite3* db) {
    if (!db)
        throw std::runtime_error("AudioFilesBase: prepare() not called");
    return db;
}

} // anonymous namespace

// ============================================================
//  Impl
// ============================================================
struct AudioFilesBase::Impl {
    std::string bookDir;
    std::string cacheDir;
    sqlite3* db = nullptr;
    mutable std::mutex mtx;

    ~Impl() {
        if (db) {
            sqlite3_close(db);
            db = nullptr;
        }
    }

    // Требует, чтобы mtx уже был захвачен.
    bool refreshLocked();
};

bool AudioFilesBase::Impl::refreshLocked() {
    auto disk = scanDisk(bookDir);

    // Что уже лежит в БД
    std::map<std::string, std::pair<int64_t, int64_t>> dbMap; // rel -> (size, mtime)
    {
        Stmt st = prepareStmt(db, "SELECT rel_path, size, mtime FROM files;");
        while (sqlite3_step(st.s) == SQLITE_ROW) {
            std::string p = reinterpret_cast<const char*>(sqlite3_column_text(st.s, 0));
            dbMap[p] = {sqlite3_column_int64(st.s, 1), sqlite3_column_int64(st.s, 2)};
        }
    }

    bool changed = false;

    exec(db, "BEGIN IMMEDIATE;");
    try {
        // --- Удаляем записи о файлах, которых больше нет на диске ---
        {
            Stmt del = prepareStmt(db, "DELETE FROM files WHERE rel_path = ?;");
            for (auto& kv : dbMap) {
                if (!disk.count(kv.first)) {
                    sqlite3_reset(del.s);
                    sqlite3_bind_text(del.s, 1, kv.first.c_str(), -1, SQLITE_TRANSIENT);
                    if (sqlite3_step(del.s) != SQLITE_DONE) {
                        throw std::runtime_error("AudioFilesBase: DELETE failed: " +
                                                 std::string(sqlite3_errmsg(db)));
                    }
                    changed = true;
                }
            }
        }

        // --- Добавляем новые / обновляем изменённые ---
        {
            Stmt ins =
                prepareStmt(db, "INSERT INTO files(rel_path, idx, duration, sample_rate, channels,"
                                " codec, bitrate, size, mtime, title)"
                                " VALUES(?, 0, ?, ?, ?, ?, ?, ?, ?, ?);");
            Stmt upd =
                prepareStmt(db, "UPDATE files SET duration=?, sample_rate=?, channels=?, codec=?,"
                                " bitrate=?, size=?, mtime=?, title=? WHERE rel_path=?;");

            for (auto& kv : disk) {
                const std::string& rel = kv.first;
                const DiskEntry& de = kv.second;
                auto it = dbMap.find(rel);
                bool need = (it == dbMap.end()) || it->second.first != de.size ||
                            it->second.second != de.mtime;
                if (!need)
                    continue;

                ProbeInfo pi = probeAudio((fs::path(bookDir) / rel).string());

                if (it == dbMap.end()) {
                    sqlite3_reset(ins.s);
                    sqlite3_bind_text(ins.s, 1, rel.c_str(), -1, SQLITE_TRANSIENT);
                    sqlite3_bind_double(ins.s, 2, pi.duration);
                    sqlite3_bind_int(ins.s, 3, pi.sampleRate);
                    sqlite3_bind_int(ins.s, 4, pi.channels);
                    sqlite3_bind_text(ins.s, 5, pi.codec.c_str(), -1, SQLITE_TRANSIENT);
                    sqlite3_bind_int64(ins.s, 6, pi.bitrate);
                    sqlite3_bind_int64(ins.s, 7, de.size);
                    sqlite3_bind_int64(ins.s, 8, de.mtime);
                    sqlite3_bind_text(ins.s, 9, pi.title.c_str(), -1, SQLITE_TRANSIENT);
                    if (sqlite3_step(ins.s) != SQLITE_DONE) {
                        throw std::runtime_error("AudioFilesBase: INSERT failed for '" + rel +
                                                 "': " + std::string(sqlite3_errmsg(db)));
                    }
                } else {
                    sqlite3_reset(upd.s);
                    sqlite3_bind_double(upd.s, 1, pi.duration);
                    sqlite3_bind_int(upd.s, 2, pi.sampleRate);
                    sqlite3_bind_int(upd.s, 3, pi.channels);
                    sqlite3_bind_text(upd.s, 4, pi.codec.c_str(), -1, SQLITE_TRANSIENT);
                    sqlite3_bind_int64(upd.s, 5, pi.bitrate);
                    sqlite3_bind_int64(upd.s, 6, de.size);
                    sqlite3_bind_int64(upd.s, 7, de.mtime);
                    sqlite3_bind_text(upd.s, 8, pi.title.c_str(), -1, SQLITE_TRANSIENT);
                    sqlite3_bind_text(upd.s, 9, rel.c_str(), -1, SQLITE_TRANSIENT);
                    if (sqlite3_step(upd.s) != SQLITE_DONE) {
                        throw std::runtime_error("AudioFilesBase: UPDATE failed for '" + rel +
                                                 "': " + std::string(sqlite3_errmsg(db)));
                    }
                }
                changed = true;
            }
        }

        // --- Переназначаем idx по natural sort ---
        {
            std::vector<std::string> paths;
            {
                Stmt st = prepareStmt(db, "SELECT rel_path FROM files;");
                while (sqlite3_step(st.s) == SQLITE_ROW) {
                    paths.emplace_back(reinterpret_cast<const char*>(sqlite3_column_text(st.s, 0)));
                }
            }
            std::sort(paths.begin(), paths.end(), [](const std::string& a, const std::string& b) {
                return naturalCompare(a, b) < 0;
            });
            Stmt upd = prepareStmt(db, "UPDATE files SET idx=? WHERE rel_path=?;");
            for (size_t k = 0; k < paths.size(); ++k) {
                sqlite3_reset(upd.s);
                sqlite3_bind_int(upd.s, 1, static_cast<int>(k));
                sqlite3_bind_text(upd.s, 2, paths[k].c_str(), -1, SQLITE_TRANSIENT);
                if (sqlite3_step(upd.s) != SQLITE_DONE) {
                    throw std::runtime_error("AudioFilesBase: re-index failed");
                }
            }
        }

        exec(db, "COMMIT;");
    } catch (...) {
        try {
            exec(db, "ROLLBACK;");
        } catch (...) {
        }
        throw;
    }

    return changed;
}

// ============================================================
//  AudioFilesBase: ctor / dtor / moves
// ============================================================
AudioFilesBase::AudioFilesBase(std::string bookDir) : impl_(std::make_unique<Impl>()) {
    if (bookDir.empty()) {
        throw std::runtime_error("AudioFilesBase: empty bookDir");
    }
    std::error_code ec;
    fs::path abs = fs::absolute(bookDir, ec);
    if (ec) {
        throw std::runtime_error("AudioFilesBase: cannot resolve '" + bookDir +
                                 "': " + ec.message());
    }
    impl_->bookDir = abs.lexically_normal().string();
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

    if (impl_->db) {
        // Уже открыто — просто синхронизируемся с диском.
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
    sqlite3* db = nullptr;
    int rc =
        sqlite3_open_v2(dbPath.c_str(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
    if (rc != SQLITE_OK) {
        std::string msg = "AudioFilesBase: cannot open '" + dbPath + "': ";
        msg += db ? sqlite3_errmsg(db) : "unknown";
        if (db)
            sqlite3_close(db);
        throw std::runtime_error(msg);
    }

    try {
        exec(db, "PRAGMA journal_mode=WAL;");
        exec(db, "PRAGMA synchronous=NORMAL;");
        exec(db, "PRAGMA foreign_keys=ON;");
        exec(db, kSchemaSql);
    } catch (...) {
        sqlite3_close(db);
        throw;
    }

    impl_->db = db;
    impl_->refreshLocked();
}

bool AudioFilesBase::refresh() {
    std::lock_guard lk(impl_->mtx);
    if (!impl_->db) {
        throw std::runtime_error("AudioFilesBase: prepare() not called");
    }
    return impl_->refreshLocked();
}

bool AudioFilesBase::isStale() const {
    std::lock_guard lk(impl_->mtx);
    if (!impl_->db)
        return true;

    auto disk = scanDisk(impl_->bookDir);

    std::map<std::string, std::pair<int64_t, int64_t>> dbMap;
    Stmt st = prepareStmt(impl_->db, "SELECT rel_path, size, mtime FROM files;");
    while (sqlite3_step(st.s) == SQLITE_ROW) {
        std::string p = reinterpret_cast<const char*>(sqlite3_column_text(st.s, 0));
        dbMap[p] = {sqlite3_column_int64(st.s, 1), sqlite3_column_int64(st.s, 2)};
    }

    if (disk.size() != dbMap.size())
        return true;
    for (auto& kv : disk) {
        auto it = dbMap.find(kv.first);
        if (it == dbMap.end())
            return true;
        if (it->second.first != kv.second.size)
            return true;
        if (it->second.second != kv.second.mtime)
            return true;
    }
    return false;
}

// ============================================================
//  Чтение метаданных
// ============================================================
int AudioFilesBase::fileCount() const {
    std::lock_guard lk(impl_->mtx);
    sqlite3* db = dbOrThrow(impl_->db);
    Stmt st = prepareStmt(db, "SELECT COUNT(*) FROM files;");
    if (sqlite3_step(st.s) != SQLITE_ROW) {
        throw std::runtime_error("AudioFilesBase: COUNT query failed");
    }
    return sqlite3_column_int(st.s, 0);
}

FileInfo AudioFilesBase::getFile(int index) const {
    std::lock_guard lk(impl_->mtx);
    sqlite3* db = dbOrThrow(impl_->db);
    Stmt st = prepareStmt(db, "SELECT id, rel_path, idx, duration, sample_rate, channels,"
                              " codec, bitrate, size, mtime, title"
                              " FROM files WHERE idx = ?;");
    sqlite3_bind_int(st.s, 1, index);
    if (sqlite3_step(st.s) != SQLITE_ROW) {
        throw std::runtime_error("AudioFilesBase: file index " + std::to_string(index) +
                                 " not found");
    }
    FileInfo fi;
    fi.id = sqlite3_column_int64(st.s, 0);
    fi.relPath = reinterpret_cast<const char*>(sqlite3_column_text(st.s, 1));
    fi.index = sqlite3_column_int(st.s, 2);
    fi.duration = sqlite3_column_double(st.s, 3);
    fi.sampleRate = sqlite3_column_int(st.s, 4);
    fi.channels = sqlite3_column_int(st.s, 5);
    fi.codec = reinterpret_cast<const char*>(sqlite3_column_text(st.s, 6));
    fi.bitrate = sqlite3_column_int64(st.s, 7);
    fi.size = sqlite3_column_int64(st.s, 8);
    fi.mtime = sqlite3_column_int64(st.s, 9);
    fi.title = reinterpret_cast<const char*>(sqlite3_column_text(st.s, 10));
    return fi;
}

std::vector<FileInfo> AudioFilesBase::allFiles() const {
    std::lock_guard lk(impl_->mtx);
    sqlite3* db = dbOrThrow(impl_->db);
    Stmt st = prepareStmt(db, "SELECT id, rel_path, idx, duration, sample_rate, channels,"
                              " codec, bitrate, size, mtime, title"
                              " FROM files ORDER BY idx;");
    std::vector<FileInfo> out;
    while (sqlite3_step(st.s) == SQLITE_ROW) {
        FileInfo fi;
        fi.id = sqlite3_column_int64(st.s, 0);
        fi.relPath = reinterpret_cast<const char*>(sqlite3_column_text(st.s, 1));
        fi.index = sqlite3_column_int(st.s, 2);
        fi.duration = sqlite3_column_double(st.s, 3);
        fi.sampleRate = sqlite3_column_int(st.s, 4);
        fi.channels = sqlite3_column_int(st.s, 5);
        fi.codec = reinterpret_cast<const char*>(sqlite3_column_text(st.s, 6));
        fi.bitrate = sqlite3_column_int64(st.s, 7);
        fi.size = sqlite3_column_int64(st.s, 8);
        fi.mtime = sqlite3_column_int64(st.s, 9);
        fi.title = reinterpret_cast<const char*>(sqlite3_column_text(st.s, 10));
        out.push_back(std::move(fi));
    }
    return out;
}

double AudioFilesBase::totalSeconds() const {
    std::lock_guard lk(impl_->mtx);
    sqlite3* db = dbOrThrow(impl_->db);
    Stmt st = prepareStmt(db, "SELECT COALESCE(SUM(duration), 0.0) FROM files;");
    if (sqlite3_step(st.s) != SQLITE_ROW) {
        throw std::runtime_error("AudioFilesBase: SUM(duration) failed");
    }
    return sqlite3_column_double(st.s, 0);
}

double AudioFilesBase::absoluteStartTime(int index) const {
    std::lock_guard lk(impl_->mtx);
    sqlite3* db = dbOrThrow(impl_->db);
    Stmt st = prepareStmt(db, "SELECT COALESCE(SUM(duration), 0.0) FROM files WHERE idx < ?;");
    sqlite3_bind_int(st.s, 1, index);
    if (sqlite3_step(st.s) != SQLITE_ROW) {
        throw std::runtime_error("AudioFilesBase: SUM(duration) WHERE idx<? failed");
    }
    return sqlite3_column_double(st.s, 0);
}

std::pair<int, double> AudioFilesBase::locateByTime(double absSeconds) const {
    std::lock_guard lk(impl_->mtx);
    sqlite3* db = dbOrThrow(impl_->db);

    Stmt st = prepareStmt(db, "SELECT idx, duration FROM files ORDER BY idx;");
    std::vector<std::pair<int, double>> rows;
    double total = 0.0;
    while (sqlite3_step(st.s) == SQLITE_ROW) {
        int idx = sqlite3_column_int(st.s, 0);
        double dur = sqlite3_column_double(st.s, 1);
        rows.emplace_back(idx, dur);
        total += dur;
    }
    if (rows.empty())
        return {-1, 0.0};

    if (absSeconds <= 0.0)
        return {rows.front().first, 0.0};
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
    // Крайний случай с плавающей точкой
    auto& last = rows.back();
    return {last.first, last.second};
}

// ============================================================
//  Сохранение прогресса и book-meta
// ============================================================
void AudioFilesBase::savePosition(const std::string& key, double seconds) {
    std::lock_guard lk(impl_->mtx);
    sqlite3* db = dbOrThrow(impl_->db);
    std::string metaKey = "position:" + key;
    std::string val = std::to_string(seconds);

    Stmt st = prepareStmt(db, "INSERT OR REPLACE INTO book_meta(key, value) VALUES(?, ?);");
    sqlite3_bind_text(st.s, 1, metaKey.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st.s, 2, val.c_str(), -1, SQLITE_TRANSIENT);
    if (sqlite3_step(st.s) != SQLITE_DONE) {
        throw std::runtime_error("AudioFilesBase: savePosition failed: " +
                                 std::string(sqlite3_errmsg(db)));
    }
}

double AudioFilesBase::loadPosition(const std::string& key) const {
    std::lock_guard lk(impl_->mtx);
    sqlite3* db = dbOrThrow(impl_->db);
    std::string metaKey = "position:" + key;

    Stmt st = prepareStmt(db, "SELECT value FROM book_meta WHERE key = ?;");
    sqlite3_bind_text(st.s, 1, metaKey.c_str(), -1, SQLITE_TRANSIENT);
    if (sqlite3_step(st.s) == SQLITE_ROW) {
        const char* v = reinterpret_cast<const char*>(sqlite3_column_text(st.s, 0));
        try {
            return v ? std::stod(v) : 0.0;
        } catch (...) {
            return 0.0;
        }
    }
    return 0.0;
}

std::string AudioFilesBase::bookMeta(const std::string& key) const {
    std::lock_guard lk(impl_->mtx);
    sqlite3* db = dbOrThrow(impl_->db);
    Stmt st = prepareStmt(db, "SELECT value FROM book_meta WHERE key = ?;");
    sqlite3_bind_text(st.s, 1, key.c_str(), -1, SQLITE_TRANSIENT);
    if (sqlite3_step(st.s) == SQLITE_ROW) {
        const char* v = reinterpret_cast<const char*>(sqlite3_column_text(st.s, 0));
        return v ? std::string(v) : std::string{};
    }
    return {};
}

void AudioFilesBase::setBookMeta(const std::string& key, const std::string& value) {
    std::lock_guard lk(impl_->mtx);
    sqlite3* db = dbOrThrow(impl_->db);
    Stmt st = prepareStmt(db, "INSERT OR REPLACE INTO book_meta(key, value) VALUES(?, ?);");
    sqlite3_bind_text(st.s, 1, key.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st.s, 2, value.c_str(), -1, SQLITE_TRANSIENT);
    if (sqlite3_step(st.s) != SQLITE_DONE) {
        throw std::runtime_error("AudioFilesBase: setBookMeta failed: " +
                                 std::string(sqlite3_errmsg(db)));
    }
}

// ============================================================
//  Служебное
// ============================================================
const std::string& AudioFilesBase::bookDir() const { return impl_->bookDir; }
const std::string& AudioFilesBase::cacheDir() const { return impl_->cacheDir; }

// Определения static constexpr — для C++14 и ниже. В C++17+ они inline,
// но повторное определение не мешает.
constexpr const char* AudioFilesBase::kKeyListen;
constexpr const char* AudioFilesBase::kKeyTranscribe;
