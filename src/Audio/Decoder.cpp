#include "reader/Audio/Decoder.hpp"
#include "reader/Audio/AudioFilesBase.hpp"
#include "reader/Logging/logging.hpp"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/channel_layout.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>
}

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

std::string avErr(int rc) {
    char buf[AV_ERROR_MAX_STRING_SIZE];
    av_strerror(rc, buf, sizeof(buf));
    return std::string(buf);
}

} // namespace

// ============================================================
//  Impl
// ============================================================
struct Decoder::Impl {
    AudioFilesBase& bd;
    AudioTarget target;
    double totalTime_ = 0.0;
    int fileCount_ = 0;

    // FFmpeg
    AVFormatContext* fmt = nullptr;
    AVCodecContext* codec = nullptr;
    SwrContext* swr = nullptr;
    AVPacket* pkt = nullptr;
    AVFrame* frame = nullptr;
    int audioStream = -1;
    AVRational timeBase = {1, 1};

    // Флаг «в pkt лежит пакет, который не удалось отправить из-за EAGAIN»
    bool hasPendingPkt_ = false;

    // Позиция
    int currentFileIdx = -1;
    double absPos = 0.0; // секунды от начала книги (позиция следующего сэмпла)
    bool finished_ = false;
    std::vector<float> pending_; // сэмплы, готовые к выдаче (после exact seek / overrun)

    Impl(AudioFilesBase& b, AudioTarget t) : bd(b), target(t) {
        auto logger = Logging::Get();

        if (target.format != AudioTarget::SampleFormat::F32) {
            logger->error("Unsupported audio sample format");
            throw std::runtime_error("Decoder: only F32 sample format is supported");
        }

        if (target.sampleRate <= 0 || target.channels <= 0) {
            logger->error("Invalid AudioTarget: sample_rate={}, channels={}", target.sampleRate,
                          target.channels);

            throw std::runtime_error("Decoder: invalid AudioTarget");
        }

        fileCount_ = bd.fileCount();
        totalTime_ = bd.totalSeconds();

        logger->info("Initializing Decoder: sample_rate={}, channels={}, "
                     "files={}, total_duration={:.2f}s",
                     target.sampleRate, target.channels, fileCount_, totalTime_);

        if (fileCount_ == 0) {
            finished_ = true;
            logger->warn("Decoder initialized with empty audio book");
        }

        pkt = av_packet_alloc();
        frame = av_frame_alloc();

        if (!pkt || !frame) {
            logger->critical("Failed to allocate FFmpeg packet or frame");

            if (pkt)
                av_packet_free(&pkt);

            if (frame)
                av_frame_free(&frame);

            throw std::runtime_error("Decoder: av_packet_alloc/av_frame_alloc failed");
        }

        logger->info("Decoder initialized successfully");
    }

    ~Impl() {
        closeFile();
        if (pkt)
            av_packet_free(&pkt);
        if (frame)
            av_frame_free(&frame);
    }

    // ---------- открытие / закрытие файла ----------

    void closeFile() {
        if (swr)
            swr_free(&swr);
        if (codec)
            avcodec_free_context(&codec);
        if (fmt)
            avformat_close_input(&fmt);
        if (pkt)
            av_packet_unref(pkt);
        if (frame)
            av_frame_unref(frame);
        audioStream = -1;
        timeBase = {1, 1};
        hasPendingPkt_ = false;
        // currentFileIdx сохраняется — помним, в каком файле работали.
    }

    void openFile(int idx) {
        auto logger = Logging::Get();

        if (idx < 0 || idx >= fileCount_) {
            throw std::runtime_error("Decoder: file index out of range: " + std::to_string(idx));
        }
        closeFile();
        try {
            FileInfo fi = bd.getFile(idx);
            std::filesystem::path absPath = std::filesystem::path(bd.bookDir()) / fi.relPath;

            logger->debug("Opening audio file: index={}, path='{}'", idx, fi.relPath);

            int rc = avformat_open_input(&fmt, absPath.string().c_str(), nullptr, nullptr);
            if (rc < 0) {
                throw std::runtime_error("Decoder: avformat_open_input('" + absPath.string() +
                                         "') failed: " + avErr(rc));
            }
            rc = avformat_find_stream_info(fmt, nullptr);
            if (rc < 0) {
                throw std::runtime_error("Decoder: avformat_find_stream_info failed for '" +
                                         absPath.string() + "': " + avErr(rc));
            }
            audioStream = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
            if (audioStream < 0) {
                throw std::runtime_error("Decoder: no audio stream in '" + absPath.string() + "'");
            }
            AVStream* st = fmt->streams[audioStream];
            const AVCodec* dec = avcodec_find_decoder(st->codecpar->codec_id);
            if (!dec) {
                throw std::runtime_error("Decoder: no decoder for codec in '" + absPath.string() +
                                         "'");
            }
            codec = avcodec_alloc_context3(dec);
            if (!codec)
                throw std::runtime_error("Decoder: avcodec_alloc_context3 failed");
            rc = avcodec_parameters_to_context(codec, st->codecpar);
            if (rc < 0) {
                throw std::runtime_error("Decoder: avcodec_parameters_to_context failed: " +
                                         avErr(rc));
            }
            rc = avcodec_open2(codec, dec, nullptr);
            if (rc < 0) {
                throw std::runtime_error("Decoder: avcodec_open2 failed: " + avErr(rc));
            }
            timeBase = st->time_base;

            int sourceChannels = 0;

            // Конфигурируем ресемплер: из нативного формата файла в target.
#if LIBAVUTIL_VERSION_INT >= AV_VERSION_INT(57, 28, 100)
            sourceChannels = codec->ch_layout.nb_channels;
            AVChannelLayout outLayout;
            av_channel_layout_default(&outLayout, target.channels);
            rc = swr_alloc_set_opts2(&swr, &outLayout, AV_SAMPLE_FMT_FLT, target.sampleRate,
                                     &codec->ch_layout, codec->sample_fmt, codec->sample_rate, 0,
                                     nullptr);
            av_channel_layout_uninit(&outLayout);
#else
            sourceChannels = codec->channels;
            rc = -1;
            if (codec->channels > 0) {
                int64_t inL = av_get_default_channel_layout(codec->channels);
                int64_t outL = av_get_default_channel_layout(target.channels);
                swr = swr_alloc_set_opts(nullptr, outL, AV_SAMPLE_FMT_FLT, target.sampleRate, inL,
                                         codec->sample_fmt, codec->sample_rate, 0, nullptr);
                rc = swr ? 0 : -1;
            }
#endif

            logger->debug("Audio codec initialized: codec='{}', sample_rate={}, channels={}",
                          dec->name ? dec->name : "unknown", codec->sample_rate, sourceChannels);

            if (rc < 0 || !swr) {
                throw std::runtime_error("Decoder: swr_alloc_set_opts2 failed: " + avErr(rc));
            }
            rc = swr_init(swr);
            if (rc < 0) {
                throw std::runtime_error("Decoder: swr_init failed: " + avErr(rc));
            }
            logger->debug("Audio resampler initialized: source_rate={}, target_rate={}, "
                          "source_channels={}, target_channels={}",
                          codec->sample_rate, target.sampleRate, sourceChannels, target.channels);

            currentFileIdx = idx;

            logger->info("Audio file opened successfully: index={}, path='{}'", idx, fi.relPath);
        } catch (const std::exception& e) {
            logger->error("Failed to open audio file: index={}, error='{}'", idx, e.what());

            closeFile();
            throw;
        } catch (...) {
            logger->critical("Failed to open audio file: index={}, unknown exception", idx);

            closeFile();
            throw;
        }
    }

    // ---------- чтение и декодирование кадров ----------

    bool readNextFrame() {
        while (true) {
            int rc = avcodec_receive_frame(codec, frame);
            if (rc == 0)
                return true;
            if (rc == AVERROR_EOF)
                return false;
            if (rc != AVERROR(EAGAIN)) {
                auto logger = Logging::Get();

                logger->error("FFmpeg failed to receive decoded frame: file_index={}, error='{}'",
                              currentFileIdx, avErr(rc));

                throw std::runtime_error("Decoder: avcodec_receive_frame failed: " + avErr(rc));
            }

            // Нужен ещё вход — читаем пакет и шлём его в декодер.
            while (true) {
                if (!hasPendingPkt_) {
                    rc = av_read_frame(fmt, pkt);
                    if (rc == AVERROR_EOF) {
                        // Сигнализируем декодеру EOF, идём в receive.
                        avcodec_send_packet(codec, nullptr);
                        break;
                    }
                    if (rc < 0) {
                        auto logger = Logging::Get();

                        logger->error(
                            "FFmpeg failed to read audio packet: file_index={}, error='{}'",
                            currentFileIdx, avErr(rc));

                        throw std::runtime_error("Decoder: av_read_frame failed: " + avErr(rc));
                    }
                    if (pkt->stream_index != audioStream) {
                        av_packet_unref(pkt);
                        continue;
                    }
                    hasPendingPkt_ = true;
                }

                rc = avcodec_send_packet(codec, pkt);
                if (rc == 0) {
                    av_packet_unref(pkt);
                    hasPendingPkt_ = false;
                    break; // отправлен, идём в receive
                }
                if (rc == AVERROR(EAGAIN)) {
                    // Буфер кодека полон — сначала надо сделать receive.
                    // pkt оставляем, попробуем отправить в следующий раз.
                    break;
                }
                av_packet_unref(pkt);
                hasPendingPkt_ = false;

                auto logger = Logging::Get();

                logger->error("FFmpeg failed to send packet to decoder: file_index={}, error='{}'",
                              currentFileIdx, avErr(rc));

                throw std::runtime_error("Decoder: avcodec_send_packet failed: " + avErr(rc));
            }
        }
    }

    std::vector<float> convertFrame(AVFrame* f) {
        if (!swr)
            throw std::runtime_error("Decoder: resampler not configured");
        int64_t delay = swr_get_delay(swr, f->sample_rate);
        int64_t maxOut =
            av_rescale_rnd(delay + f->nb_samples, target.sampleRate, f->sample_rate, AV_ROUND_UP);
        if (maxOut <= 0)
            return {};
        std::vector<float> buf(static_cast<size_t>(maxOut) * target.channels);
        uint8_t* outPtr = reinterpret_cast<uint8_t*>(buf.data());
        int got =
            swr_convert(swr, &outPtr, static_cast<int>(maxOut),
                        const_cast<const uint8_t**>(reinterpret_cast<uint8_t**>(f->extended_data)),
                        f->nb_samples);
        if (got < 0) {
            auto logger = Logging::Get();

            logger->error("Audio resampling failed: file_index={}, error='{}'", currentFileIdx,
                          avErr(got));

            throw std::runtime_error("Decoder: swr_convert failed: " + avErr(got));
        }
        buf.resize(static_cast<size_t>(got) * target.channels);
        return buf;
    }

    std::vector<float> flushSwr() {
        if (!swr)
            return {};
        int64_t maxOut = swr_get_out_samples(swr, 0);
        if (maxOut <= 0)
            return {};
        std::vector<float> buf(static_cast<size_t>(maxOut) * target.channels);
        uint8_t* outPtr = reinterpret_cast<uint8_t*>(buf.data());
        int got = swr_convert(swr, &outPtr, static_cast<int>(maxOut), nullptr, 0);
        if (got <= 0)
            return {};
        buf.resize(static_cast<size_t>(got) * target.channels);
        return buf;
    }

    // ---------- seek ----------

    void seek(double absTarget, bool exact) {
        if (!std::isfinite(absTarget)) {
            throw std::runtime_error("Decoder: seek target must be finite");
        }

        auto logger = Logging::Get();

        logger->debug("Audio seek requested: target={:.2f}s, exact={}, current_position={:.2f}s",
                      absTarget, exact, absPos);

        if (absTarget <= 0.0)
            absTarget = 0.0;
        if (absTarget >= totalTime_) {
            logger->debug("Seek target exceeds audio duration: target={:.2f}s", absTarget);

            pending_.clear();
            closeFile();
            absPos = totalTime_;
            finished_ = true;
            return;
        }
        if (fileCount_ == 0) {
            absPos = 0;
            finished_ = true;
            return;
        }

        auto [fileIdx, offset] = bd.locateByTime(absTarget);

        if (fileIdx < 0) {
            logger->error("Failed to locate audio file for seek: target={:.2f}s", absTarget);

            throw std::runtime_error("Decoder: locateByTime returned -1");
        }

        logger->debug("Seek target resolved: file_index={}, file_offset={:.2f}s", fileIdx, offset);

        pending_.clear();
        if (fileIdx != currentFileIdx || fmt == nullptr) {
            openFile(fileIdx);
        }

        int64_t ts = static_cast<int64_t>(offset / av_q2d(timeBase));
        int rc = av_seek_frame(fmt, audioStream, ts, AVSEEK_FLAG_BACKWARD);
        if (rc < 0) {
            logger->error("FFmpeg seek failed: file_index={}, target={:.2f}s, error='{}'", fileIdx,
                          offset, avErr(rc));

            throw std::runtime_error("Decoder: av_seek_frame failed: " + avErr(rc));
        }
        avcodec_flush_buffers(codec);
        if (swr_init(swr) < 0) {
            throw std::runtime_error("Decoder: swr_init after seek failed");
        }
        av_packet_unref(pkt);
        av_frame_unref(frame);
        hasPendingPkt_ = false;
        finished_ = false;

        double fileStart = bd.absoluteStartTime(fileIdx);
        double rate = static_cast<double>(target.sampleRate) * target.channels;

        if (!exact) {
            // Один кадр — чтобы узнать, куда реально попали.
            if (!readNextFrame()) {
                absPos = fileStart;
                if (fileIdx + 1 >= fileCount_)
                    finished_ = true;
                return;
            }
            double frameStart =
                (frame->pts != AV_NOPTS_VALUE) ? frame->pts * av_q2d(timeBase) : 0.0;
            pending_ = convertFrame(frame);
            absPos = fileStart + frameStart;
            return;
        }

        // exact: декодируем кадры и отбрасываем сэмплы до offset.
        std::vector<float> buffer;
        double firstFrameStart = -1.0;
        bool reachedTarget = false;
        while (readNextFrame()) {
            if (firstFrameStart < 0.0) {
                firstFrameStart =
                    (frame->pts != AV_NOPTS_VALUE) ? frame->pts * av_q2d(timeBase) : 0.0;
            }
            auto fb = convertFrame(frame);
            buffer.insert(buffer.end(), fb.begin(), fb.end());
            if (firstFrameStart + buffer.size() / rate >= offset) {
                reachedTarget = true;
                break;
            }
        }

        if (buffer.empty() || !reachedTarget) {
            // EOF случился раньше цели — отдадим то, что успели.
            absPos =
                fileStart + (firstFrameStart > 0.0 ? firstFrameStart : 0.0) + buffer.size() / rate;
            if (absPos > totalTime_)
                absPos = totalTime_;
            pending_ = std::move(buffer);
            if (absPos >= totalTime_)
                finished_ = true;
            return;
        }

        double dropSeconds = offset - firstFrameStart;
        if (dropSeconds < 0.0)
            dropSeconds = 0.0;
        size_t dropSamples = static_cast<size_t>(dropSeconds * rate);
        dropSamples -= dropSamples % target.channels; // выравниваем по кадрам
        if (dropSamples > buffer.size())
            dropSamples = buffer.size();
        pending_.assign(buffer.begin() + dropSamples, buffer.end());
        absPos = fileStart + offset;
        if (absPos > totalTime_)
            absPos = totalTime_;

        logger->debug("Audio seek completed: file_index={}, position={:.2f}s, exact={}",
                      currentFileIdx, absPos, exact);
    }

    // ---------- декодирование ----------

    std::vector<float> decode(double seconds) {
        if (!std::isfinite(seconds)) {
            throw std::runtime_error("Decoder: seconds must be finite");
        }

        if (seconds < 0.0) {
            throw std::runtime_error("Decoder: negative seconds");
        }

        double rate = static_cast<double>(target.sampleRate) * target.channels;
        size_t targetFloats = static_cast<size_t>(seconds * rate);

        std::vector<float> out;
        out.reserve(targetFloats);

        while (out.size() < targetFloats && !finished_) {
            // 1) Сначала — что уже готово (после exact seek / предыдущего overrun).
            if (!pending_.empty()) {
                size_t need = targetFloats - out.size();
                size_t take = std::min(need, pending_.size());
                out.insert(out.end(), pending_.begin(), pending_.begin() + take);
                pending_.erase(pending_.begin(), pending_.begin() + take);
                continue;
            }

            // 2) Открываем следующий файл (или завершаемся).
            if (fmt == nullptr) {
                int nextIdx = (currentFileIdx < 0) ? 0 : currentFileIdx + 1;
                if (nextIdx >= fileCount_) {
                    finished_ = true;
                    break;
                }
                openFile(nextIdx);
                continue;
            }

            // 3) Читаем кадр. EOF — сбрасываем swr, закрываем файл, идём дальше.
            if (!readNextFrame()) {
                auto tail = flushSwr();
                if (!tail.empty()) {
                    pending_.insert(pending_.end(), tail.begin(), tail.end());
                }
                closeFile();
                continue;
            }

            // 4) Ресемплим, отдаём сколько нужно, остаток — в pending_.
            auto fb = convertFrame(frame);
            size_t need = targetFloats - out.size();
            size_t take = std::min(need, fb.size());
            out.insert(out.end(), fb.begin(), fb.begin() + take);
            if (take < fb.size()) {
                pending_.insert(pending_.end(), fb.begin() + take, fb.end());
            }
        }

        double produced = static_cast<double>(out.size()) / rate;
        absPos += produced;
        if (absPos > totalTime_)
            absPos = totalTime_;
        if (fmt == nullptr && pending_.empty() && absPos >= totalTime_) {
            finished_ = true;
        }
        return out;
    }
};

// ============================================================
//  Public API
// ============================================================

Decoder::Decoder(AudioFilesBase& bd, AudioTarget target)
    : impl_(std::make_unique<Impl>(bd, target)) {}

Decoder::~Decoder() = default;
Decoder::Decoder(Decoder&&) noexcept = default;
Decoder& Decoder::operator=(Decoder&&) noexcept = default;

std::vector<float> Decoder::decodeNext(double seconds) { return impl_->decode(seconds); }

void Decoder::jump_forward(double seconds, bool exact) {
    impl_->seek(impl_->absPos + seconds, exact);
}

void Decoder::jump_back(double seconds, bool exact) { impl_->seek(impl_->absPos - seconds, exact); }

void Decoder::seekTo(double absSeconds, bool exact) { impl_->seek(absSeconds, exact); }

void Decoder::reset() { impl_->seek(0.0, true); }

bool Decoder::finished() const { return impl_->finished_; }

double Decoder::getPosition() const {
    double p = impl_->absPos;
    if (p < 0)
        p = 0;
    if (p > impl_->totalTime_)
        p = impl_->totalTime_;
    return p;
}

double Decoder::totalTime() const { return impl_->totalTime_; }

std::pair<int, double> Decoder::currentFilePos() const {
    if (impl_->currentFileIdx < 0)
        return {-1, 0.0};
    double start = impl_->bd.absoluteStartTime(impl_->currentFileIdx);
    double pos = impl_->absPos - start;
    if (pos < 0)
        pos = 0;
    return {impl_->currentFileIdx, pos};
}
