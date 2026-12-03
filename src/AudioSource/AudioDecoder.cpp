#include "reader/audio/AudioDecoder.hpp"
#include "reader/audio/AudioCache.hpp"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <fstream>
#include <stdexcept>
#include <unordered_map>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
}

namespace {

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

    if (swr_alloc_set_opts2(&ctx.swr, &out_layout, AV_SAMPLE_FMT_FLT, reader::audio::kSampleRate,
                            &in_layout, ctx.dec->sample_fmt, ctx.dec->sample_rate, 0,
                            nullptr) < 0 ||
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

// Атомарное сохранение декодированных сэмплов: запись в .tmp -> flush -> rename в .bin
void saveBinaryCacheAtomic(const std::filesystem::path& cachePath,
                           const std::vector<float>& samples) {
    std::filesystem::create_directories(cachePath.parent_path());
    std::filesystem::path tempPath = reader::audio::getTempCacheFilePath(cachePath);

    {
        std::ofstream file(tempPath, std::ios::binary | std::ios::trunc);
        if (!file) {
            throw std::runtime_error("Failed to open temp cache file for writing: " +
                                     tempPath.string());
        }
        if (!samples.empty()) {
            file.write(reinterpret_cast<const char*>(samples.data()),
                       static_cast<std::streamsize>(samples.size() * sizeof(float)));
        }
        file.flush();
        if (!file) {
            throw std::runtime_error("Failed to flush temp cache file: " + tempPath.string());
        }
    }

    std::error_code ec;
    std::filesystem::rename(tempPath, cachePath, ec);
    if (ec) {
        std::filesystem::remove(tempPath, ec);
        throw std::runtime_error("Failed to atomically rename cache file to: " +
                                 cachePath.string());
    }
}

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

int64_t currentTimestamp() {
    return static_cast<int64_t>(
        std::chrono::system_clock::to_time_t(std::chrono::system_clock::now()));
}

int64_t getFileModifiedTimestamp(const std::filesystem::path& filePath) {
    auto ftime = std::filesystem::last_write_time(filePath);
    auto sctp = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
        ftime - std::filesystem::file_time_type::clock::now() + std::chrono::system_clock::now());
    return static_cast<int64_t>(std::chrono::system_clock::to_time_t(sctp));
}

} // namespace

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

    database_.beginTransaction();
    try {
        std::string absBookPath = std::filesystem::absolute(directoryPath_).string();
        int64_t now = currentTimestamp();

        auto bookOpt = database_.findBook(absBookPath);
        if (!bookOpt) {
            bookId_ = database_.insertBook(absBookPath, 0, static_cast<int64_t>(foundFiles.size()),
                                           now);
        } else {
            bookId_ = bookOpt->id;
        }

        auto existingRecords = database_.getFilesForBook(bookId_);
        std::unordered_map<std::string, AudioFileRecord> existingMap;
        for (const auto& rec : existingRecords) {
            existingMap[rec.path] = rec;
        }

        // 1. Удаляем из БД записи о файлах, которых больше нет в папке
        std::unordered_map<std::string, bool> currentPaths;
        for (const auto& fp : foundFiles) {
            currentPaths[std::filesystem::absolute(fp).string()] = true;
        }
        for (const auto& existing : existingRecords) {
            if (currentPaths.find(existing.path) == currentPaths.end()) {
                database_.deleteFile(existing.id);
                // Удаляем осиротевший файл кэша, если остался
                std::error_code ec;
                std::filesystem::remove(
                    reader::audio::getCacheFilePath(directoryPath_, existing.path), ec);
            }
        }

        // 2. Валидируем префикс отсортированных файлов.
        // Декодированные файлы обязаны образовывать непрерывный префикс с начала книги,
        // так как startSample каждого следующего файла зависит от длительности всех предыдущих.
        files_.clear();
        files_.reserve(foundFiles.size());

        bool prefixValid = true;
        int64_t currentStartSample = 0;
        size_t firstUndecodedIdx = foundFiles.size();

        for (size_t i = 0; i < foundFiles.size(); ++i) {
            const auto& filePath = foundFiles[i];
            std::string absFilePath = std::filesystem::absolute(filePath).string();
            int64_t fileSize = static_cast<int64_t>(std::filesystem::file_size(filePath));
            int64_t modTime = getFileModifiedTimestamp(filePath);
            int64_t fileOrder = static_cast<int64_t>(i + 1);

            std::filesystem::path cachePath =
                reader::audio::getCacheFilePath(directoryPath_, filePath);

            // Подчищаем недописанный .tmp файл от возможного прошлого падения
            std::error_code ec;
            std::filesystem::remove(reader::audio::getTempCacheFilePath(cachePath), ec);

            auto it = existingMap.find(absFilePath);
            bool fileAlreadyValid = false;

            if (prefixValid && it != existingMap.end()) {
                const auto& prev = it->second;
                // Проверяем целостность: флаг в БД, порядок, размер, дата изменения и наличие .bin
                if (prev.isDecoded && prev.fileOrder == fileOrder && prev.fileSize == fileSize &&
                    prev.modifiedAt == modTime && std::filesystem::exists(cachePath)) {
                    int64_t expectedCacheBytes =
                        prev.durationSamples * static_cast<int64_t>(sizeof(float));
                    if (static_cast<int64_t>(std::filesystem::file_size(cachePath, ec)) ==
                        expectedCacheBytes) {
                        fileAlreadyValid = true;
                    }
                }
            }

            AudioFileRecord rec;
            rec.bookId = bookId_;
            rec.path = absFilePath;
            rec.fileOrder = fileOrder;
            rec.fileSize = fileSize;
            rec.modifiedAt = modTime;

            if (fileAlreadyValid) {
                rec.durationSamples = it->second.durationSamples;
                rec.startSample = currentStartSample;
                rec.endSample = currentStartSample + rec.durationSamples;
                rec.isDecoded = true;
                currentStartSample = rec.endSample;
            } else {
                // Как только встретился первый неготовый/измененный файл, префикс прерывается:
                // этот и все последующие файлы должны быть декодированы заново.
                if (prefixValid) {
                    prefixValid = false;
                    firstUndecodedIdx = i;
                }
                rec.durationSamples = 0;
                rec.startSample = currentStartSample;
                rec.endSample = currentStartSample;
                rec.isDecoded = false;
            }

            if (it == existingMap.end()) {
                rec.id = database_.insertFile(rec);
            } else {
                rec.id = it->second.id;
                database_.updateFile(rec);
            }

            files_.push_back(rec);
        }

        nextFileIndex_ = firstUndecodedIdx;
        decodedSamples_ = currentStartSample;

        // Обновляем в книге актуальный прогресс уже готовых сэмплов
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

    AudioFileRecord& rec = files_[nextFileIndex_];
    std::filesystem::path filePath(rec.path);
    std::filesystem::path cachePath = reader::audio::getCacheFilePath(directoryPath_, filePath);

    // 1. Декодируем аудио в оперативную память
    std::vector<float> samples = decodeAudioFileToFloat(filePath);
    int64_t duration = static_cast<int64_t>(samples.size());

    // 2. Атомарно записываем кэш на диск (.tmp -> .bin)
    saveBinaryCacheAtomic(cachePath, samples);

    // 3. Короткой транзакцией фиксируем готовность файла и прогресс книги в БД.
    // Если программа упадет до этого момента, при перезапуске prepare() увидит isDecoded == false
    // и корректно передекодирует файл.
    rec.durationSamples = duration;
    rec.startSample = decodedSamples_;
    rec.endSample = decodedSamples_ + duration;
    rec.isDecoded = true;

    int64_t newTotalDecodedSamples = rec.endSample;
    int64_t now = currentTimestamp();

    database_.beginTransaction();
    try {
        database_.updateFile(rec);
        database_.updateBook(bookId_, newTotalDecodedSamples, static_cast<int64_t>(files_.size()),
                             now);
        database_.commitTransaction();
    } catch (...) {
        database_.rollbackTransaction();
        rec.isDecoded = false;
        throw;
    }

    decodedSamples_ = newTotalDecodedSamples;
    ++nextFileIndex_;
    return true;
}

void AudioDecoder::decodeAll() {
    while (decodeNext()) {
    }
}