#include "reader/audio/AudioSource.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <unordered_map>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
}

namespace {

constexpr int kRate = 16000;
constexpr const char* kCacheDirName = ".audio_cache";

// RAII обертка для безопасного управления ресурсами FFmpeg
struct FFmpegDecoderContext {
    AVFormatContext* fmt = nullptr;
    AVCodecContext* dec = nullptr;
    SwrContext* swr = nullptr;
    AVPacket* pkt = nullptr;
    AVFrame* frame = nullptr;

    ~FFmpegDecoderContext() {
        if (swr != nullptr) {
            swr_free(&swr);
        }
        if (dec != nullptr) {
            avcodec_free_context(&dec);
        }
        if (fmt != nullptr) {
            avformat_close_input(&fmt);
        }
        if (pkt != nullptr) {
            av_packet_free(&pkt);
        }
        if (frame != nullptr) {
            av_frame_free(&frame);
        }
    }

    FFmpegDecoderContext(const FFmpegDecoderContext&) = delete;
    FFmpegDecoderContext& operator=(const FFmpegDecoderContext&) = delete;
    FFmpegDecoderContext() = default;
};

// Полное декодирование аудиофайла в 16 кГц моно PCM float вектор
std::vector<float> decodeAudioFileToFloat(const std::filesystem::path& filePath) {
    FFmpegDecoderContext ctx;

    if (avformat_open_input(&ctx.fmt, filePath.string().c_str(), nullptr, nullptr) < 0) {
        throw std::runtime_error("Failed to open audio file: " + filePath.string());
    }

    if (avformat_find_stream_info(ctx.fmt, nullptr) < 0) {
        throw std::runtime_error("Failed to find stream info: " + filePath.string());
    }

    const AVCodec* codec = nullptr;
    int streamIdx = av_find_best_stream(ctx.fmt, AVMEDIA_TYPE_AUDIO, -1, -1, &codec, 0);
    if (streamIdx < 0 || !codec) {
        throw std::runtime_error("No audio stream found in file: " + filePath.string());
    }

    ctx.dec = avcodec_alloc_context3(codec);
    if (!ctx.dec) {
        throw std::runtime_error("Failed to allocate codec context");
    }

    if (avcodec_parameters_to_context(ctx.dec, ctx.fmt->streams[streamIdx]->codecpar) < 0) {
        throw std::runtime_error("Failed to copy codec parameters to context");
    }

    if (avcodec_open2(ctx.dec, codec, nullptr) < 0) {
        throw std::runtime_error("Failed to open codec");
    }

    AVChannelLayout out_layout;
    av_channel_layout_default(&out_layout, 1); // mono
    AVChannelLayout in_layout = ctx.dec->ch_layout;
    if (in_layout.order == AV_CHANNEL_ORDER_UNSPEC) {
        av_channel_layout_default(&in_layout, in_layout.nb_channels ? in_layout.nb_channels : 2);
    }

    if (swr_alloc_set_opts2(&ctx.swr, &out_layout, AV_SAMPLE_FMT_FLT, kRate, &in_layout,
                            ctx.dec->sample_fmt, ctx.dec->sample_rate, 0, nullptr) < 0 ||
        swr_init(ctx.swr) < 0) {
        throw std::runtime_error("Failed to initialize resampler for file: " + filePath.string());
    }

    ctx.pkt = av_packet_alloc();
    ctx.frame = av_frame_alloc();
    if (!ctx.pkt || !ctx.frame) {
        throw std::runtime_error("Failed to allocate AVPacket or AVFrame");
    }

    std::vector<float> decodedSamples;
    std::vector<float> tmpBuffer;

    auto handleFrame = [&](AVFrame* fr) {
        int maxOut = swr_get_out_samples(ctx.swr, fr->nb_samples);
        if (static_cast<int>(tmpBuffer.size()) < maxOut) {
            tmpBuffer.resize(maxOut);
        }
        uint8_t* outp = reinterpret_cast<uint8_t*>(tmpBuffer.data());
        int n = swr_convert(ctx.swr, &outp, maxOut, const_cast<const uint8_t**>(fr->extended_data),
                            fr->nb_samples);
        if (n > 0) {
            decodedSamples.insert(decodedSamples.end(), tmpBuffer.begin(), tmpBuffer.begin() + n);
        }
    };

    auto drain = [&]() {
        while (avcodec_receive_frame(ctx.dec, ctx.frame) == 0) {
            handleFrame(ctx.frame);
            av_frame_unref(ctx.frame);
        }
    };

    while (av_read_frame(ctx.fmt, ctx.pkt) >= 0) {
        if (ctx.pkt->stream_index == streamIdx) {
            if (avcodec_send_packet(ctx.dec, ctx.pkt) >= 0) {
                drain();
            }
        }
        av_packet_unref(ctx.pkt);
    }

    // Flush decoder
    avcodec_send_packet(ctx.dec, nullptr);
    drain();

    // Flush resampler remaining samples
    int delayed = swr_get_out_samples(ctx.swr, 0);
    if (delayed > 0) {
        if (static_cast<int>(tmpBuffer.size()) < delayed) {
            tmpBuffer.resize(delayed);
        }
        uint8_t* outp = reinterpret_cast<uint8_t*>(tmpBuffer.data());
        int n = swr_convert(ctx.swr, &outp, delayed, nullptr, 0);
        if (n > 0) {
            decodedSamples.insert(decodedSamples.end(), tmpBuffer.begin(), tmpBuffer.begin() + n);
        }
    }

    return decodedSamples;
}

// Сохранение декодированных сэмплов в бинарный файл кэша
void saveBinaryCache(const std::filesystem::path& cachePath, const std::vector<float>& samples) {
    std::filesystem::create_directories(cachePath.parent_path());
    std::ofstream file(cachePath, std::ios::binary);
    if (!file) {
        throw std::runtime_error("Failed to write binary cache file: " + cachePath.string());
    }
    file.write(reinterpret_cast<const char*>(samples.data()),
               static_cast<std::streamsize>(samples.size() * sizeof(float)));
}

// Загрузка конкретного сегмента сэмплов из бинарного кэша
std::vector<float> loadBinaryCacheSegment(const std::filesystem::path& cachePath,
                                          int64_t startSample, int64_t durationSamples) {
    std::ifstream file(cachePath, std::ios::binary | std::ios::ate);
    if (!file) {
        throw std::runtime_error("Failed to read binary cache file: " + cachePath.string());
    }

    auto fileSize = file.tellg();
    int64_t totalSamples = static_cast<int64_t>(fileSize) / static_cast<int64_t>(sizeof(float));

    std::vector<float> out(static_cast<size_t>(durationSamples), 0.0f);

    if (startSample >= totalSamples || durationSamples <= 0) {
        return out;
    }

    int64_t validSamples = std::min(durationSamples, totalSamples - startSample);
    if (validSamples > 0) {
        file.seekg(startSample * static_cast<int64_t>(sizeof(float)), std::ios::beg);
        file.read(reinterpret_cast<char*>(out.data()),
                  validSamples * static_cast<int64_t>(sizeof(float)));
    }

    return out;
}

} // namespace

// Natural sorting functor for file names (e.g. 1.mp3, 2.mp3, 10.mp3)
struct NaturalLess {
    bool operator()(const std::filesystem::path& lhs, const std::filesystem::path& rhs) const {
        return compare(lhs.filename().string(), rhs.filename().string());
    }

  private:
    static bool compare(const std::string& lhs, const std::string& rhs) {
        std::size_t lhsIndex = 0;
        std::size_t rhsIndex = 0;

        while (lhsIndex < lhs.size() && rhsIndex < rhs.size()) {
            const auto lhsChar = static_cast<unsigned char>(lhs[lhsIndex]);
            const auto rhsChar = static_cast<unsigned char>(rhs[rhsIndex]);

            const bool lhsIsDigit = std::isdigit(lhsChar) != 0;
            const bool rhsIsDigit = std::isdigit(rhsChar) != 0;

            if (lhsIsDigit && rhsIsDigit) {
                const auto lhsNumber = parseNumber(lhs, lhsIndex);
                const auto rhsNumber = parseNumber(rhs, rhsIndex);

                if (lhsNumber != rhsNumber) {
                    return lhsNumber < rhsNumber;
                }
            } else {
                if (lhsChar != rhsChar) {
                    return lhsChar < rhsChar;
                }
                ++lhsIndex;
                ++rhsIndex;
            }
        }
        return lhs.size() < rhs.size();
    }

    static unsigned long long parseNumber(const std::string& str, std::size_t& index) {
        unsigned long long number = 0;
        constexpr unsigned int DECIMAL_BASE = 10;

        while (index < str.size() && std::isdigit(static_cast<unsigned char>(str[index])) != 0) {
            number = (number * DECIMAL_BASE) + (str[index] - '0');
            ++index;
        }
        return number;
    }
};

AudioSource::AudioSource(const std::string& directoryPath, AudioTranscriber& transcriber,
                         AudioLibraryDatabase& database)
    : directoryPath_(directoryPath), transcriber_(transcriber), database_(database), bookId_(-1),
      totalDurationSamples_(0) {

    if (!std::filesystem::exists(directoryPath_) ||
        !std::filesystem::is_directory(directoryPath_)) {
        throw std::runtime_error("Directory does not exist or is not a directory: " +
                                 directoryPath);
    }

    synchronizeFiles();
}

double AudioSource::duration() const noexcept {
    return static_cast<double>(totalDurationSamples_) / static_cast<double>(kRate);
}

int64_t AudioSource::durationSamples() const noexcept { return totalDurationSamples_; }

size_t AudioSource::fileCount() const noexcept { return cachedFiles_.size(); }

void AudioSource::synchronizeFiles() {
    database_.beginTransaction();
    try {
        std::vector<std::filesystem::path> foundFiles;
        const std::vector<std::string> exts = {".mp3", ".wav", ".flac", ".m4a",
                                               ".ogg", ".aac", ".opus"};

        for (const auto& entry : std::filesystem::directory_iterator(directoryPath_)) {
            if (entry.is_regular_file()) {
                auto ext = entry.path().extension().string();
                std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
                if (std::find(exts.begin(), exts.end(), ext) != exts.end()) {
                    foundFiles.push_back(entry.path());
                }
            }
        }

        if (foundFiles.empty()) {
            throw std::runtime_error("No supported audio files found in directory: " +
                                     directoryPath_.string());
        }

        std::sort(foundFiles.begin(), foundFiles.end(), NaturalLess());

        std::string absBookPath = std::filesystem::absolute(directoryPath_).string();
        auto bookOpt = database_.findBook(absBookPath);
        int64_t now = static_cast<int64_t>(
            std::chrono::system_clock::to_time_t(std::chrono::system_clock::now()));

        if (!bookOpt) {
            bookId_ = database_.insertBook(absBookPath, 0, 0, now);
        } else {
            bookId_ = bookOpt->id;
        }

        auto existingRecords = database_.getFilesForBook(bookId_);
        std::unordered_map<std::string, AudioFileRecord> existingMap;
        for (const auto& rec : existingRecords) {
            existingMap[rec.path] = rec;
        }

        std::vector<AudioFileRecord> updatedRecords;
        int64_t currentStartSample = 0;
        int64_t fileOrder = 1;

        std::filesystem::path cacheDir = directoryPath_ / kCacheDirName;

        for (const auto& filePath : foundFiles) {
            std::string absFilePath = std::filesystem::absolute(filePath).string();
            auto fileSize = static_cast<int64_t>(std::filesystem::file_size(filePath));

            auto ftime = std::filesystem::last_write_time(filePath);
            auto sctp = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
                ftime - std::filesystem::file_time_type::clock::now() +
                std::chrono::system_clock::now());
            int64_t modTime = static_cast<int64_t>(std::chrono::system_clock::to_time_t(sctp));

            int64_t durationSamples = 0;
            bool needsDecode = true;

            std::filesystem::path cacheFilePath =
                cacheDir / (filePath.filename().string() + ".bin");

            auto it = existingMap.find(absFilePath);
            if (it != existingMap.end()) {
                if (it->second.fileSize == fileSize && it->second.modifiedAt == modTime &&
                    std::filesystem::exists(cacheFilePath)) {
                    durationSamples = it->second.durationSamples;
                    needsDecode = false;
                }
            }

            if (needsDecode) {
                // Полное декодирование файла в оперативную память при синхронизации
                auto decodedSamples = decodeAudioFileToFloat(filePath);
                durationSamples = static_cast<int64_t>(decodedSamples.size());
                // Сохранение в бинарный кэш на диск
                saveBinaryCache(cacheFilePath, decodedSamples);
            }

            AudioFileRecord rec;
            rec.bookId = bookId_;
            rec.path = absFilePath;
            rec.fileOrder = fileOrder++;
            rec.durationSamples = durationSamples;
            rec.startSample = currentStartSample;
            rec.endSample = currentStartSample + durationSamples;
            rec.fileSize = fileSize;
            rec.modifiedAt = modTime;

            if (it == existingMap.end()) {
                database_.insertFile(rec);
            } else {
                rec.id = it->second.id;
                database_.updateFile(rec);
            }

            currentStartSample = rec.endSample;
            updatedRecords.push_back(rec);
        }

        // Удаление записей об утерянных файлах
        for (const auto& existing : existingRecords) {
            bool found = false;
            for (const auto& updated : updatedRecords) {
                if (existing.id == updated.id) {
                    found = true;
                    break;
                }
            }
            if (!found) {
                database_.deleteFile(existing.id);
            }
        }

        totalDurationSamples_ = currentStartSample;
        cachedFiles_ = updatedRecords;
        database_.updateBook(bookId_, totalDurationSamples_,
                             static_cast<int64_t>(cachedFiles_.size()), now);

        database_.commitTransaction();
    } catch (...) {
        database_.rollbackTransaction();
        throw;
    }
}

std::string AudioSource::transcribe(double startSeconds, double durationSeconds) {
    if (!std::isfinite(startSeconds) || !std::isfinite(durationSeconds)) {
        throw std::invalid_argument("Start seconds and duration seconds must be finite numbers.");
    }
    if (startSeconds < 0.0) {
        throw std::out_of_range("Start seconds cannot be negative.");
    }
    if (durationSeconds <= 0.0) {
        throw std::out_of_range("Duration seconds must be strictly positive.");
    }

    int64_t startSample =
        static_cast<int64_t>(std::round(startSeconds * static_cast<double>(kRate)));
    int64_t requestedDurationSamples =
        static_cast<int64_t>(std::round(durationSeconds * static_cast<double>(kRate)));
    int64_t endSample = startSample + requestedDurationSamples;

    if (endSample < startSample || startSample >= totalDurationSamples_ ||
        endSample > totalDurationSamples_) {
        throw std::out_of_range("Requested time interval is out of the book bounds.");
    }

    auto intersectingFiles = database_.findFilesIntersecting(bookId_, startSample, endSample);

    std::vector<float> combinedSamples;
    combinedSamples.reserve(requestedDurationSamples);

    std::filesystem::path cacheDir = directoryPath_ / kCacheDirName;

    for (const auto& file : intersectingFiles) {
        int64_t fragStart = std::max(startSample, file.startSample);
        int64_t fragEnd = std::min(endSample, file.endSample);

        int64_t localStartSample = fragStart - file.startSample;
        int64_t localDurationSamples = fragEnd - fragStart;

        // Путь к соответствующему бинарному файлу кэша
        std::filesystem::path origPath(file.path);
        std::filesystem::path cacheFilePath = cacheDir / (origPath.filename().string() + ".bin");

        // Быстрое чтение сегмента напрямую из бинарника без FFmpeg
        auto fileSamples =
            loadBinaryCacheSegment(cacheFilePath, localStartSample, localDurationSamples);
        combinedSamples.insert(combinedSamples.end(), fileSamples.begin(), fileSamples.end());
    }

    return transcriber_.transcribeSamples(combinedSamples);
}
