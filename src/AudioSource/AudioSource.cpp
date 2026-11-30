#include "reader/audio/AudioSource.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
// #include <fstream>
#include <stdexcept>
#include <unordered_map>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
}
#include <algorithm>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace {

constexpr int kRate = 16000;

struct Decoder {
    AVFormatContext* fmt = nullptr;
    AVCodecContext* dec = nullptr;
    SwrContext* swr = nullptr;
    AVPacket* pkt = nullptr;
    AVFrame* frame = nullptr;
    int stream = -1;
    AVRational tb{1, 1};
    std::string path;
    std::vector<float> tmp; // буфер ресемплера, переиспользуется

    ~Decoder() { close(); }

    void close() {
        if (swr)
            swr_free(&swr);
        if (dec)
            avcodec_free_context(&dec);
        if (fmt)
            avformat_close_input(&fmt);
        if (pkt)
            av_packet_free(&pkt);
        if (frame)
            av_frame_free(&frame);
        stream = -1;
        path.clear();
    }

    bool open(const std::string& p) {
        close();
        if (avformat_open_input(&fmt, p.c_str(), nullptr, nullptr) < 0) {
            close();
            return false;
        }
        if (avformat_find_stream_info(fmt, nullptr) < 0) {
            close();
            return false;
        }

        const AVCodec* codec = nullptr;
        stream = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, &codec, 0);
        if (stream < 0 || !codec) {
            close();
            return false;
        }

        dec = avcodec_alloc_context3(codec);
        if (!dec) {
            close();
            return false;
        }
        avcodec_parameters_to_context(dec, fmt->streams[stream]->codecpar);
        if (avcodec_open2(dec, codec, nullptr) < 0) {
            close();
            return false;
        }
        tb = fmt->streams[stream]->time_base;

        AVChannelLayout out_layout;
        av_channel_layout_default(&out_layout, 1); // mono
        AVChannelLayout in_layout = dec->ch_layout;
        if (in_layout.order == AV_CHANNEL_ORDER_UNSPEC)
            av_channel_layout_default(&in_layout,
                                      in_layout.nb_channels ? in_layout.nb_channels : 2);

        if (swr_alloc_set_opts2(&swr, &out_layout, AV_SAMPLE_FMT_FLT, kRate, &in_layout,
                                dec->sample_fmt, dec->sample_rate, 0, nullptr) < 0 ||
            swr_init(swr) < 0) {
            close();
            return false;
        }

        pkt = av_packet_alloc();
        frame = av_frame_alloc();
        path = p;
        return true;
    }
};

thread_local Decoder g_dec;

} // namespace

std::vector<float> AudioSource::extractAudioSegmentDirect(const std::string& filePath,
                                                          int64_t localStartSample,
                                                          int64_t localDurationSamples) {
    if (localDurationSamples <= 0)
        return {};
    if (localStartSample < 0)
        localStartSample = 0;

    std::vector<float> out(static_cast<size_t>(localDurationSamples), 0.0f); // хвост = тишина
    Decoder& d = g_dec;

    if (d.path != filePath && !d.open(filePath))
        return out;

    // --- seek на ближайшую точку ДО нужной позиции ---
    const int64_t seekTs = av_rescale_q(localStartSample, AVRational{1, kRate}, d.tb);
    if (av_seek_frame(d.fmt, d.stream, seekTs, AVSEEK_FLAG_BACKWARD) < 0) {
        d.close();
        return out;
    }
    avcodec_flush_buffers(d.dec);
    swr_close(d.swr); // сбросить внутренние буферы ресемплера
    swr_init(d.swr);

    const int64_t endSample = localStartSample + localDurationSamples;
    int64_t curPos = -1; // позиция (в сэмплах 16 кГц) первого сэмпла следующего блока
    bool done = false;

    auto handleFrame = [&](AVFrame* fr) {
        if (curPos < 0) {
            int64_t pts = fr->best_effort_timestamp;
            curPos = (pts == AV_NOPTS_VALUE) ? localStartSample
                                             : av_rescale_q(pts, d.tb, AVRational{1, kRate});
        }
        const int maxOut = swr_get_out_samples(d.swr, fr->nb_samples);
        if (static_cast<int>(d.tmp.size()) < maxOut)
            d.tmp.resize(maxOut);
        uint8_t* outp = reinterpret_cast<uint8_t*>(d.tmp.data());
        const int n = swr_convert(d.swr, &outp, maxOut,
                                  const_cast<const uint8_t**>(fr->extended_data), fr->nb_samples);
        if (n <= 0)
            return;

        const int64_t srcBeg = std::max<int64_t>(0, localStartSample - curPos);
        const int64_t dstBeg = std::max<int64_t>(0, curPos - localStartSample);
        const int64_t cnt = std::min<int64_t>(n - srcBeg, localDurationSamples - dstBeg);
        if (cnt > 0)
            std::memcpy(out.data() + dstBeg, d.tmp.data() + srcBeg, cnt * sizeof(float));

        curPos += n;
        if (curPos >= endSample)
            done = true;
    };

    auto drain = [&]() {
        while (!done && avcodec_receive_frame(d.dec, d.frame) == 0) {
            handleFrame(d.frame);
            av_frame_unref(d.frame);
        }
    };

    while (!done && av_read_frame(d.fmt, d.pkt) >= 0) {
        if (d.pkt->stream_index == d.stream) {
            if (avcodec_send_packet(d.dec, d.pkt) >= 0)
                drain();
        }
        av_packet_unref(d.pkt);
    }
    if (!done) { // EOF: вычитать остаток из декодера
        avcodec_send_packet(d.dec, nullptr);
        drain();
    }
    return out;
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
    return static_cast<double>(totalDurationSamples_) / 16000.0;
}

int64_t AudioSource::durationSamples() const noexcept { return totalDurationSamples_; }

size_t AudioSource::fileCount() const noexcept { return cachedFiles_.size(); }

int64_t AudioSource::getFileDurationInSamples(const std::filesystem::path& filePath) {
    // NOTE: For maximum speed in production, use a fast C-library decoder (like libsndfile,
    // minimp3, or FFmpeg libavformat) instead of spawning external ffprobe processes.
    // Fallback implementation logic placeholder:
    // Decode file or query audio stream info to get exact sample count at 16kHz mono.
    // Example placeholder:
    return 16000 * 60 * 10; // 10 minutes default fallback per file if decoder is integrated
}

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

        for (const auto& filePath : foundFiles) {
            std::string absFilePath = std::filesystem::absolute(filePath).string();
            auto fileSize = static_cast<int64_t>(std::filesystem::file_size(filePath));

            auto ftime = std::filesystem::last_write_time(filePath);
            auto sctp = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
                ftime - std::filesystem::file_time_type::clock::now() +
                std::chrono::system_clock::now());
            int64_t modTime = static_cast<int64_t>(std::chrono::system_clock::to_time_t(sctp));

            int64_t durationSamples = 0;
            bool needsUpdate = true;

            auto it = existingMap.find(absFilePath);
            if (it != existingMap.end()) {
                if (it->second.fileSize == fileSize && it->second.modifiedAt == modTime) {
                    durationSamples = it->second.durationSamples;
                    needsUpdate = false;
                }
            }

            if (needsUpdate) {
                durationSamples = getFileDurationInSamples(filePath);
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
    // Boundary checks & safety validations
    if (!std::isfinite(startSeconds) || !std::isfinite(durationSeconds)) {
        throw std::invalid_argument("Start seconds and duration seconds must be finite numbers.");
    }
    if (startSeconds < 0.0) {
        throw std::out_of_range("Start seconds cannot be negative.");
    }
    if (durationSeconds <= 0.0) {
        throw std::out_of_range("Duration seconds must be strictly positive.");
    }

    int64_t startSample = static_cast<int64_t>(std::round(startSeconds * 16000.0));
    int64_t requestedDurationSamples = static_cast<int64_t>(std::round(durationSeconds * 16000.0));
    int64_t endSample = startSample + requestedDurationSamples;

    // Check for integer overflow or out of bounds limits
    if (endSample < startSample || startSample >= totalDurationSamples_ ||
        endSample > totalDurationSamples_) {
        throw std::out_of_range("Requested time interval is out of the book bounds.");
    }

    auto intersectingFiles = database_.findFilesIntersecting(bookId_, startSample, endSample);

    // Pre-allocate total buffer size for zero reallocation overhead during batch loop
    std::vector<float> combinedSamples;
    combinedSamples.reserve(requestedDurationSamples);

    for (const auto& file : intersectingFiles) {
        int64_t fragStart = std::max(startSample, file.startSample);
        int64_t fragEnd = std::min(endSample, file.endSample);

        int64_t localStartSample = fragStart - file.startSample;
        int64_t localDurationSamples = fragEnd - fragStart;

        auto fileSamples =
            extractAudioSegmentDirect(file.path, localStartSample, localDurationSamples);
        combinedSamples.insert(combinedSamples.end(), fileSamples.begin(), fileSamples.end());
    }

    return transcriber_.transcribeSamples(combinedSamples);
}
