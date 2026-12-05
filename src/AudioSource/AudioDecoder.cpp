#include "reader/audio/AudioDecoder.hpp"
#include "reader/audio/AudioCache.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/error.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
}

namespace {

// =============================================================================
//  Мелкие утилиты
// =============================================================================

std::string ffmpegError(int errorCode) {
    char buffer[AV_ERROR_MAX_STRING_SIZE] = {0};
    av_strerror(errorCode, buffer, sizeof(buffer));
    return buffer;
}

std::string toLower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}

std::string withLeadingDot(std::string extension) {
    if (!extension.empty() && extension.front() != '.') {
        extension.insert(extension.begin(), '.');
    }
    return extension;
}

// =============================================================================
//  RAII-обёртка ресурсов FFmpeg
// =============================================================================

struct FFmpegDecoderContext {
    AVFormatContext* format = nullptr;
    AVCodecContext* codec = nullptr;
    SwrContext* swr = nullptr;
    AVPacket* packet = nullptr;
    AVFrame* frame = nullptr;

    FFmpegDecoderContext() = default;
    FFmpegDecoderContext(const FFmpegDecoderContext&) = delete;
    FFmpegDecoderContext& operator=(const FFmpegDecoderContext&) = delete;

    ~FFmpegDecoderContext() {
        if (swr)
            swr_free(&swr);
        if (frame)
            av_frame_free(&frame);
        if (packet)
            av_packet_free(&packet);
        if (codec)
            avcodec_free_context(&codec);
        if (format)
            avformat_close_input(&format);
    }
};

enum class ProbeResult { Ok, OpenFailed, NoAudioStream };

ProbeResult probeAudio(const std::filesystem::path& filePath, std::string* errorOut = nullptr) {
    AVFormatContext* format = nullptr;
    const std::string pathStr = filePath.string();

    int rc = avformat_open_input(&format, pathStr.c_str(), nullptr, nullptr);
    if (rc < 0) {
        if (errorOut)
            *errorOut = ffmpegError(rc);
        return ProbeResult::OpenFailed;
    }

    int streamIdx = av_find_best_stream(format, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (streamIdx < 0) {
        rc = avformat_find_stream_info(format, nullptr);
        if (rc >= 0) {
            streamIdx = av_find_best_stream(format, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
        } else if (errorOut) {
            *errorOut = ffmpegError(rc);
        }
    }

    avformat_close_input(&format);
    return streamIdx >= 0 ? ProbeResult::Ok : ProbeResult::NoAudioStream;
}

// =============================================================================
//  Быстрая проверка: содержит ли файл аудио-поток
// =============================================================================
//
// Используется на этапе prepare(), чтобы отсеять не-аудио файлы (обложки,
// субтитры и т.п.), которые случайно попали в каталог с расширением,
// известным FFmpeg. Полное декодирование не выполняется.
//
// Замечание по надёжности: для ряда форматов (в т.ч. некоторых mp3 с
// нестандартным/ID3v2-заголовком) AVStream, созданный во время
// avformat_open_input, ещё не имеет заполненного codecpar — av_find_best_stream
// на этом этапе возвращает AVERROR_STREAM_NOT_FOUND. Поэтому при неудаче
// «быстрого пути» обязательно вызываем avformat_find_stream_info.
bool hasAudioStream(const std::filesystem::path& filePath) {
    AVFormatContext* format = nullptr;
    const std::string pathStr = filePath.string();

    if (avformat_open_input(&format, pathStr.c_str(), nullptr, nullptr) < 0) {
        return false;
    }

    int streamIdx = av_find_best_stream(format, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);

    if (streamIdx < 0) {
        // Медленный путь: заставляем FFmpeg прочитать заголовки/фреймы,
        // чтобы заполнить codecpar у потоков.
        if (avformat_find_stream_info(format, nullptr) >= 0) {
            streamIdx = av_find_best_stream(format, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
        }
    }

    avformat_close_input(&format);
    return streamIdx >= 0;
}

// =============================================================================
//  Полное декодирование файла в моно float @ kSampleRate
// =============================================================================

std::vector<float> decodeAudioFileToFloat(const std::filesystem::path& filePath) {
    const std::string pathStr = filePath.string();
    FFmpegDecoderContext ctx;

    // ---- 1. Открыть контейнер -------------------------------------------
    int rc = avformat_open_input(&ctx.format, pathStr.c_str(), nullptr, nullptr);
    if (rc < 0) {
        throw std::runtime_error("Cannot open audio file '" + pathStr + "': " + ffmpegError(rc));
    }

    rc = avformat_find_stream_info(ctx.format, nullptr);
    if (rc < 0) {
        throw std::runtime_error("Cannot read stream info from '" + pathStr +
                                 "': " + ffmpegError(rc));
    }

    // ---- 2. Найти аудио-поток -------------------------------------------
    const AVCodec* decoder = nullptr;
    const int streamIndex =
        av_find_best_stream(ctx.format, AVMEDIA_TYPE_AUDIO, -1, -1, &decoder, 0);
    if (streamIndex < 0) {
        throw std::runtime_error("File contains no audio stream: " + pathStr);
    }
    if (decoder == nullptr) {
        throw std::runtime_error("No decoder available for audio stream in: " + pathStr);
    }

    // ---- 3. Создать и открыть декодер -----------------------------------
    ctx.codec = avcodec_alloc_context3(decoder);
    if (ctx.codec == nullptr) {
        throw std::runtime_error("avcodec_alloc_context3() failed for: " + pathStr);
    }

    rc = avcodec_parameters_to_context(ctx.codec, ctx.format->streams[streamIndex]->codecpar);
    if (rc < 0) {
        throw std::runtime_error("Cannot copy codec parameters from '" + pathStr +
                                 "': " + ffmpegError(rc));
    }

    if (ctx.codec->sample_rate <= 0) {
        throw std::runtime_error("Invalid sample rate in: " + pathStr);
    }
    if (ctx.codec->sample_fmt == AV_SAMPLE_FMT_NONE) {
        throw std::runtime_error("Unknown sample format in: " + pathStr);
    }

    rc = avcodec_open2(ctx.codec, decoder, nullptr);
    if (rc < 0) {
        throw std::runtime_error("Cannot open decoder for '" + pathStr + "': " + ffmpegError(rc));
    }

    // ---- 4. Настроить ресемплер (любой формат -> mono float @ kSampleRate)
    AVChannelLayout outLayout;
    av_channel_layout_default(&outLayout, 1); // mono

    AVChannelLayout inLayout = ctx.codec->ch_layout;
    if (inLayout.order == AV_CHANNEL_ORDER_UNSPEC) {
        const int channels = (inLayout.nb_channels > 0) ? inLayout.nb_channels : 2;
        av_channel_layout_default(&inLayout, channels);
    }

    rc = swr_alloc_set_opts2(&ctx.swr, &outLayout, AV_SAMPLE_FMT_FLT, reader::audio::kSampleRate,
                             &inLayout, ctx.codec->sample_fmt, ctx.codec->sample_rate, 0, nullptr);
    if (rc < 0) {
        throw std::runtime_error("swr_alloc_set_opts2() failed for '" + pathStr +
                                 "': " + ffmpegError(rc));
    }
    if (swr_init(ctx.swr) < 0) {
        throw std::runtime_error("swr_init() failed for: " + pathStr);
    }

    ctx.packet = av_packet_alloc();
    ctx.frame = av_frame_alloc();
    if (ctx.packet == nullptr || ctx.frame == nullptr) {
        throw std::runtime_error("Cannot allocate packet/frame for: " + pathStr);
    }

    // ---- 5. Цикл декодирования ------------------------------------------
    std::vector<float> samples;
    std::vector<float> scratch;

    auto appendResampledFrame = [&](const AVFrame* frame) {
        const int maxOut = swr_get_out_samples(ctx.swr, frame->nb_samples);
        if (maxOut <= 0)
            return;

        if (scratch.size() < static_cast<std::size_t>(maxOut)) {
            scratch.resize(static_cast<std::size_t>(maxOut));
        }

        uint8_t* outData = reinterpret_cast<uint8_t*>(scratch.data());
        const int produced =
            swr_convert(ctx.swr, &outData, maxOut,
                        const_cast<const uint8_t**>(frame->extended_data), frame->nb_samples);
        if (produced > 0) {
            samples.insert(samples.end(), scratch.begin(), scratch.begin() + produced);
        }
    };

    auto drainDecoder = [&]() {
        while (true) {
            const int receiveRc = avcodec_receive_frame(ctx.codec, ctx.frame);
            if (receiveRc == AVERROR(EAGAIN) || receiveRc == AVERROR_EOF)
                break;
            if (receiveRc < 0) {
                throw std::runtime_error("avcodec_receive_frame() failed for '" + pathStr +
                                         "': " + ffmpegError(receiveRc));
            }
            appendResampledFrame(ctx.frame);
            av_frame_unref(ctx.frame);
        }
    };

    while (true) {
        const int readRc = av_read_frame(ctx.format, ctx.packet);
        if (readRc == AVERROR_EOF)
            break;
        if (readRc < 0) {
            throw std::runtime_error("av_read_frame() failed for '" + pathStr +
                                     "': " + ffmpegError(readRc));
        }

        if (ctx.packet->stream_index == streamIndex) {
            int sendRc = avcodec_send_packet(ctx.codec, ctx.packet);
            // EAGAIN = переполнен буфер декодера, надо сначала вычитать кадры.
            if (sendRc == AVERROR(EAGAIN)) {
                drainDecoder();
                sendRc = avcodec_send_packet(ctx.codec, ctx.packet);
            }
            if (sendRc < 0) {
                throw std::runtime_error("avcodec_send_packet() failed for '" + pathStr +
                                         "': " + ffmpegError(sendRc));
            }
            drainDecoder();
        }
        av_packet_unref(ctx.packet);
    }

    // ---- 6. Сброс декодера и ресемплера ---------------------------------
    avcodec_send_packet(ctx.codec, nullptr);
    drainDecoder();

    const int delayed = swr_get_out_samples(ctx.swr, 0);
    if (delayed > 0) {
        if (scratch.size() < static_cast<std::size_t>(delayed)) {
            scratch.resize(static_cast<std::size_t>(delayed));
        }
        uint8_t* outData = reinterpret_cast<uint8_t*>(scratch.data());
        const int produced = swr_convert(ctx.swr, &outData, delayed, nullptr, 0);
        if (produced > 0) {
            samples.insert(samples.end(), scratch.begin(), scratch.begin() + produced);
        }
    }

    return samples;
}

// =============================================================================
//  Атомарная запись бинарного кэша (.tmp -> .bin)
// =============================================================================

void saveBinaryCacheAtomic(const std::filesystem::path& cachePath,
                           const std::vector<float>& samples) {
    std::error_code ec;

    std::filesystem::create_directories(cachePath.parent_path(), ec);
    if (ec) {
        throw std::runtime_error("Cannot create cache directory '" +
                                 cachePath.parent_path().string() + "': " + ec.message());
    }

    const std::filesystem::path tempPath = reader::audio::getTempCacheFilePath(cachePath);

    {
        std::ofstream file(tempPath, std::ios::binary | std::ios::trunc);
        if (!file) {
            throw std::runtime_error("Cannot open temp cache file for writing: " +
                                     tempPath.string());
        }

        if (!samples.empty()) {
            file.write(reinterpret_cast<const char*>(samples.data()),
                       static_cast<std::streamsize>(samples.size() * sizeof(float)));
        }
        file.flush();
        if (!file) {
            file.close();
            std::filesystem::remove(tempPath, ec);
            throw std::runtime_error("Failed to write temp cache file: " + tempPath.string());
        }
    }

    std::filesystem::rename(tempPath, cachePath, ec);
    if (ec) {
        std::filesystem::remove(tempPath, ec);
        throw std::runtime_error("Cannot rename cache file to '" + cachePath.string() +
                                 "': " + ec.message());
    }
}

// =============================================================================
//  Естественная сортировка: "track2" < "track10"
// =============================================================================

struct NaturalLess {
    bool operator()(const std::filesystem::path& lhs, const std::filesystem::path& rhs) const {
        return compareNaturally(lhs.filename().string(), rhs.filename().string());
    }

  private:
    static bool compareNaturally(const std::string& lhs, const std::string& rhs) {
        std::size_t li = 0;
        std::size_t ri = 0;

        while (li < lhs.size() && ri < rhs.size()) {
            const auto lc = static_cast<unsigned char>(lhs[li]);
            const auto rc = static_cast<unsigned char>(rhs[ri]);
            const bool lDigit = std::isdigit(lc) != 0;
            const bool rDigit = std::isdigit(rc) != 0;

            if (lDigit && rDigit) {
                const auto lNum = parseNumber(lhs, li);
                const auto rNum = parseNumber(rhs, ri);
                if (lNum != rNum)
                    return lNum < rNum;
            } else {
                if (lc != rc)
                    return lc < rc;
                ++li;
                ++ri;
            }
        }
        return lhs.size() < rhs.size();
    }

    static unsigned long long parseNumber(const std::string& str, std::size_t& index) {
        constexpr unsigned int kBase = 10;
        unsigned long long value = 0;
        while (index < str.size() && std::isdigit(static_cast<unsigned char>(str[index])) != 0) {
            value = value * kBase + static_cast<unsigned int>(str[index] - '0');
            ++index;
        }
        return value;
    }
};

// =============================================================================
//  Динамический список расширений, известных FFmpeg
// =============================================================================
//
// Возвращает все расширения (с точкой, в нижнем регистре), которые умеет
// открывать текущая сборка FFmpeg. Это даёт покрытие всех форматов без
// хардкода. Demuxer'ы без файлового ввода (AVFMT_NOFILE) пропускаются.
std::unordered_set<std::string> collectFfmpegExtensions() {
    std::unordered_set<std::string> extensions;

    void* iterator = nullptr;
    const AVInputFormat* inputFormat = nullptr;
    int totalDemuxers = 0;
    int withExtensions = 0;
    while ((inputFormat = av_demuxer_iterate(&iterator)) != nullptr) {
        ++totalDemuxers;
        if (inputFormat->extensions == nullptr)
            continue;
        ++withExtensions;

        const std::string_view list(inputFormat->extensions);
        std::size_t start = 0;
        while (start < list.size()) {
            std::size_t comma = list.find(',', start);
            if (comma == std::string_view::npos)
                comma = list.size();

            std::string extension(list.substr(start, comma - start));
            if (!extension.empty()) {
                extensions.insert(withLeadingDot(toLower(std::move(extension))));
            }
            start = comma + 1;
        }
    }

    for (const char* ext :
         {"wav", "mp3", "flac", "ogg", "m4a", "aac", "opus", "wma", "aiff", "mp4"}) {
        extensions.insert(std::string(".") + ext);
    }

    std::fprintf(stderr,
                 "[AudioDecoder] FFmpeg: %d demuxers, %d with extensions, "
                 "%zu extensions collected\n",
                 totalDemuxers, withExtensions, extensions.size());
    return extensions;
}

// =============================================================================
//  Временные метки
// =============================================================================

int64_t currentTimestamp() {
    return static_cast<int64_t>(
        std::chrono::system_clock::to_time_t(std::chrono::system_clock::now()));
}

int64_t getFileModifiedTimestamp(const std::filesystem::path& filePath) {
    const auto fileTime = std::filesystem::last_write_time(filePath);
    const auto systemTime = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
        fileTime - std::filesystem::file_time_type::clock::now() +
        std::chrono::system_clock::now());
    return static_cast<int64_t>(std::chrono::system_clock::to_time_t(systemTime));
}

// =============================================================================
//  Кандидаты: файлы-аудио, отсортированные естественным образом
// =============================================================================

struct FileCandidate {
    std::filesystem::path path;
    std::string absolutePath;
    int64_t fileSize = 0;
    int64_t modTime = 0;
};

std::vector<FileCandidate> findCandidateFiles(const std::filesystem::path& directory) {
    const auto supportedExtensions = collectFfmpegExtensions();
    std::vector<FileCandidate> result;

    for (const auto& entry : std::filesystem::directory_iterator(
             directory, std::filesystem::directory_options::skip_permission_denied)) {
        if (!entry.is_regular_file())
            continue;

        const std::string extension = toLower(entry.path().extension().string());
        if (extension.empty() || supportedExtensions.count(extension) == 0)
            continue;

        std::error_code ec;
        const auto size = std::filesystem::file_size(entry.path(), ec);
        if (ec)
            continue; // файл исчез/недоступен — пропускаем

        FileCandidate candidate;
        candidate.path = entry.path();
        candidate.absolutePath = std::filesystem::absolute(entry.path()).string();
        candidate.fileSize = static_cast<int64_t>(size);
        candidate.modTime = getFileModifiedTimestamp(entry.path());
        result.push_back(std::move(candidate));
    }

    std::sort(result.begin(), result.end(), [](const FileCandidate& a, const FileCandidate& b) {
        return NaturalLess{}(a.path, b.path);
    });
    return result;
}

// =============================================================================
//  Валидация кэша с учётом непрерывного префикса
// =============================================================================

bool isCachedFileValid(const AudioFileRecord& record, int64_t expectedOrder,
                       const FileCandidate& candidate, const std::filesystem::path& cachePath) {
    if (!record.isDecoded)
        return false;
    if (record.fileOrder != expectedOrder)
        return false;
    if (record.fileSize != candidate.fileSize)
        return false;
    if (record.modifiedAt != candidate.modTime)
        return false;
    if (!std::filesystem::exists(cachePath))
        return false;

    std::error_code ec;
    const auto actualBytes = std::filesystem::file_size(cachePath, ec);
    if (ec)
        return false;

    const int64_t expectedBytes = record.durationSamples * static_cast<int64_t>(sizeof(float));
    return static_cast<int64_t>(actualBytes) == expectedBytes;
}

} // namespace

// =============================================================================
//  AudioDecoder
// =============================================================================

AudioDecoder::AudioDecoder(const std::string& directoryPath, AudioLibraryDatabase& database)
    : directoryPath_(directoryPath), database_(database) {
    if (!std::filesystem::exists(directoryPath_) ||
        !std::filesystem::is_directory(directoryPath_)) {
        throw std::runtime_error("Directory does not exist or is not a directory: " +
                                 directoryPath);
    }
}

double AudioDecoder::decodedSeconds() const noexcept {
    return reader::audio::samplesToSeconds(decodedSamples_);
}

void AudioDecoder::prepare() {
    // 1. Кандидаты по расширениям, отсортированные по имени.
    auto candidates = findCandidateFiles(directoryPath_);
    if (candidates.empty()) {
        throw std::runtime_error("No supported audio files found in directory: " +
                                 directoryPath_.string());
    }

    database_.beginTransaction();
    try {
        const std::string absoluteBookPath = std::filesystem::absolute(directoryPath_).string();
        const int64_t now = currentTimestamp();
        const int64_t fileCount = static_cast<int64_t>(candidates.size());

        // 2. Книга: вставить или найти существующую.
        if (const auto bookOpt = database_.findBook(absoluteBookPath)) {
            bookId_ = bookOpt->id;
        } else {
            bookId_ = database_.insertBook(absoluteBookPath, 0, fileCount, now);
        }

        // 3. Существующие записи — в map по пути.
        const auto existingRecords = database_.getFilesForBook(bookId_);
        std::unordered_map<std::string, AudioFileRecord> existingByPath;
        existingByPath.reserve(existingRecords.size());
        for (const auto& record : existingRecords) {
            existingByPath.emplace(record.path, record);
        }

        // 4. Фильтр: отбрасываем не-аудио. Для уже закэшированных файлов
        //    пробу не делаем — верим кэшу (он содержит выровненные сэмплы).
        std::vector<FileCandidate> audioCandidates;
        audioCandidates.reserve(candidates.size());
        for (auto& candidate : candidates) {
            const auto it = existingByPath.find(candidate.absolutePath);
            const bool cacheLooksUsable = it != existingByPath.end() && it->second.isDecoded &&
                                          it->second.fileSize == candidate.fileSize &&
                                          it->second.modifiedAt == candidate.modTime;

            if (cacheLooksUsable) {
                audioCandidates.push_back(std::move(candidate));
                continue;
            }

            std::string probeError;
            if (probeAudio(candidate.path, &probeError) == ProbeResult::Ok) {
                audioCandidates.push_back(std::move(candidate));
            } else {
                // Полезно для отладки: пользователь видит, какие файлы пропущены.
                std::fprintf(stderr, "[AudioDecoder] Skip '%s': %s\n",
                             candidate.absolutePath.c_str(),
                             probeError.empty() ? "no audio stream" : probeError.c_str());
            }
        }

        if (audioCandidates.empty()) {
            throw std::runtime_error("No decodable audio files found in directory: " +
                                     directoryPath_.string());
        }

        // 5. Удаляем из БД записи об исчезнувших файлах (и их кэш).
        std::unordered_set<std::string> currentPaths;
        currentPaths.reserve(audioCandidates.size());
        for (const auto& candidate : audioCandidates) {
            currentPaths.insert(candidate.absolutePath);
        }

        for (const auto& record : existingRecords) {
            if (currentPaths.count(record.path) != 0)
                continue;

            database_.deleteFile(record.id);
            std::error_code ec;
            std::filesystem::remove(reader::audio::getCacheFilePath(directoryPath_, record.path),
                                    ec);
        }

        // 5a. Нейтрализуем file_order у существующих записей, чтобы
        //     избежать UNIQUE(book_id, file_order) при переупорядочивании
        //     (например, вставка файла в середину книги). Используем
        //     уникальные отрицательные значения, ключ — record.id.
        //     Оригинальные значения file_order сохранены в existingByPath
        //     (map загружена ДО нейтрализации), поэтому isCachedFileValid()
        //     продолжает работать корректно.
        for (const auto& record : existingRecords) {
            if (currentPaths.count(record.path) == 0)
                continue; // запись уже удалена выше
            AudioFileRecord neutral = record;
            neutral.fileOrder = -(record.id + 1); // уникально: id >= 1
            database_.updateFile(neutral);
        }

        // 6. Синхронизация: собираем files_, обновляем записи в БД.
        //
        //    Кэш обязан образовывать непрерывный префикс: startSample
        //    каждого файла = сумма длительностей всех предыдущих. Как
        //    только встретили «неготовый» файл — префикс прерывается, и
        //    этот + все последующие файлы будут перекодированы.
        files_.clear();
        files_.reserve(audioCandidates.size());

        bool prefixStillValid = true;
        int64_t currentStartSample = 0;
        std::size_t firstUndecodedIndex = audioCandidates.size();

        for (std::size_t i = 0; i < audioCandidates.size(); ++i) {
            const auto& candidate = audioCandidates[i];
            const int64_t fileOrder = static_cast<int64_t>(i + 1);

            const std::filesystem::path cachePath =
                reader::audio::getCacheFilePath(directoryPath_, candidate.path);

            // Подчищаем .tmp от возможного прошлого падения.
            std::error_code ec;
            std::filesystem::remove(reader::audio::getTempCacheFilePath(cachePath), ec);

            const auto existingIt = existingByPath.find(candidate.absolutePath);
            const bool hasExistingRecord = (existingIt != existingByPath.end());
            const bool reusable =
                prefixStillValid && hasExistingRecord &&
                isCachedFileValid(existingIt->second, fileOrder, candidate, cachePath);

            AudioFileRecord record;
            record.bookId = bookId_;
            record.path = candidate.absolutePath;
            record.fileOrder = fileOrder;
            record.fileSize = candidate.fileSize;
            record.modifiedAt = candidate.modTime;

            if (reusable) {
                record.durationSamples = existingIt->second.durationSamples;
                record.startSample = currentStartSample;
                record.endSample = currentStartSample + record.durationSamples;
                record.isDecoded = true;
                currentStartSample = record.endSample;
            } else {
                if (prefixStillValid) {
                    prefixStillValid = false;
                    firstUndecodedIndex = i;
                }
                record.durationSamples = 0;
                record.startSample = currentStartSample;
                record.endSample = currentStartSample;
                record.isDecoded = false;
            }

            if (hasExistingRecord) {
                record.id = existingIt->second.id;
                database_.updateFile(record);
            } else {
                record.id = database_.insertFile(record);
            }

            files_.push_back(std::move(record));
        }

        nextFileIndex_ = firstUndecodedIndex;
        decodedSamples_ = currentStartSample;

        database_.updateBook(bookId_, decodedSamples_, static_cast<int64_t>(files_.size()), now);
        database_.commitTransaction();
    } catch (...) {
        database_.rollbackTransaction();
        throw;
    }
}

bool AudioDecoder::decodeNext() {
    if (bookId_ < 0) {
        throw std::logic_error("AudioDecoder::prepare() must be called before decodeNext().");
    }

    if (nextFileIndex_ >= files_.size()) {
        return false;
    }

    AudioFileRecord& record = files_[nextFileIndex_];
    const std::filesystem::path filePath(record.path);
    const std::filesystem::path cachePath =
        reader::audio::getCacheFilePath(directoryPath_, filePath);

    // 1. Декодирование в память.
    const std::vector<float> samples = decodeAudioFileToFloat(filePath);
    const int64_t duration = static_cast<int64_t>(samples.size());

    // 2. Атомарная запись кэша на диск.
    saveBinaryCacheAtomic(cachePath, samples);

    // 3. Фиксация в БД короткой транзакцией. Падение до commit корректно
    //    обрабатывается на следующем prepare() (isDecoded останется false).
    record.durationSamples = duration;
    record.startSample = decodedSamples_;
    record.endSample = decodedSamples_ + duration;
    record.isDecoded = true;

    const int64_t newTotalDecoded = record.endSample;
    const int64_t now = currentTimestamp();

    database_.beginTransaction();
    try {
        database_.updateFile(record);
        database_.updateBook(bookId_, newTotalDecoded, static_cast<int64_t>(files_.size()), now);
        database_.commitTransaction();
    } catch (...) {
        database_.rollbackTransaction();
        record.isDecoded = false;
        throw;
    }

    decodedSamples_ = newTotalDecoded;
    ++nextFileIndex_;
    return true;
}

void AudioDecoder::decodeAll() {
    while (decodeNext()) {
        // intentionally empty
    }
}
