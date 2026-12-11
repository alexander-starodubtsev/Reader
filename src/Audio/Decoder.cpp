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

std::string avErr(int errorCode) {
    char buf[AV_ERROR_MAX_STRING_SIZE];
    av_strerror(errorCode, buf, sizeof(buf));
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
    int audioStreamIndex = -1;
    AVRational timeBase = {1, 1};

    // Flag “pkt contains a packet that could not be sent due to EAGAIN”
    bool hasPendingPkt_ = false;

    // Position
    int currentFileIdx = -1;
    double absPos = 0.0; // seconds from the beginning of the book (position of the next sample)
    bool finished_ = false;
    std::vector<float> pending_; // samples ready to be issued (after exact seek / overrun)

    Impl(AudioFilesBase& audioFilesBase, AudioTarget audioTarget)
        : bd(audioFilesBase), target(audioTarget) {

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

        if ((pkt == nullptr) || (frame == nullptr)) {
            logger->critical("Failed to allocate FFmpeg packet or frame");

            if (pkt != nullptr) {
                av_packet_free(&pkt);
            }

            if (frame != nullptr) {
                av_frame_free(&frame);
            }

            throw std::runtime_error("Decoder: av_packet_alloc/av_frame_alloc failed");
        }

        logger->info("Decoder initialized successfully");
    }

    ~Impl() {
        closeFile();
        if (pkt != nullptr) {
            av_packet_free(&pkt);
        }
        if (frame != nullptr) {
            av_frame_free(&frame);
        }
    }

    // ---------- opening / closing a file ----------

    void closeFile() {
        if (swr != nullptr) {
            swr_free(&swr);
        }
        if (codec != nullptr) {
            avcodec_free_context(&codec);
        }
        if (fmt != nullptr) {
            avformat_close_input(&fmt);
        }
        if (pkt != nullptr) {
            av_packet_unref(pkt);
        }
        if (frame != nullptr) {
            av_frame_unref(frame);
        }
        audioStreamIndex = -1;
        timeBase = {1, 1};
        hasPendingPkt_ = false;
        // currentFileIdx is saved - we remember which file we worked in
    }

    void openFile(int idx) {
        auto logger = Logging::Get();

        if (idx < 0 || idx >= fileCount_) {
            throw std::runtime_error("Decoder: file index out of range: " + std::to_string(idx));
        }
        closeFile();
        try {
            FileInfo fileInfo = bd.getFile(idx);
            std::filesystem::path absPath = std::filesystem::path(bd.bookDir()) / fileInfo.relPath;

            logger->debug("Opening audio file: index={}, path='{}'", idx, fileInfo.relPath);

            int resultCode = avformat_open_input(&fmt, absPath.string().c_str(), nullptr, nullptr);
            if (resultCode < 0) {
                throw std::runtime_error("Decoder: avformat_open_input('" + absPath.string() +
                                         "') failed: " + avErr(resultCode));
            }
            resultCode = avformat_find_stream_info(fmt, nullptr);
            if (resultCode < 0) {
                throw std::runtime_error("Decoder: avformat_find_stream_info failed for '" +
                                         absPath.string() + "': " + avErr(resultCode));
            }
            audioStreamIndex = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
            if (audioStreamIndex < 0) {
                throw std::runtime_error("Decoder: no audio stream in '" + absPath.string() + "'");
            }
            AVStream* audioStream = fmt->streams[audioStreamIndex];
            const AVCodec* dec = avcodec_find_decoder(audioStream->codecpar->codec_id);
            if (dec == nullptr) {
                throw std::runtime_error("Decoder: no decoder for codec in '" + absPath.string() +
                                         "'");
            }
            codec = avcodec_alloc_context3(dec);
            if (codec == nullptr) {
                throw std::runtime_error("Decoder: avcodec_alloc_context3 failed");
            }
            resultCode = avcodec_parameters_to_context(codec, audioStream->codecpar);
            if (resultCode < 0) {
                throw std::runtime_error("Decoder: avcodec_parameters_to_context failed: " +
                                         avErr(resultCode));
            }
            resultCode = avcodec_open2(codec, dec, nullptr);
            if (resultCode < 0) {
                throw std::runtime_error("Decoder: avcodec_open2 failed: " + avErr(resultCode));
            }
            timeBase = audioStream->time_base;

            int sourceChannels = 0;

            // Configure the resampler: from the native file format to the target
#if LIBAVUTIL_VERSION_INT >= AV_VERSION_INT(57, 28, 100)
            sourceChannels = codec->ch_layout.nb_channels;
            AVChannelLayout outLayout;
            av_channel_layout_default(&outLayout, target.channels);
            resultCode = swr_alloc_set_opts2(&swr, &outLayout, AV_SAMPLE_FMT_FLT, target.sampleRate,
                                             &codec->ch_layout, codec->sample_fmt,
                                             codec->sample_rate, 0, nullptr);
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
                          (dec->name != nullptr) ? dec->name : "unknown", codec->sample_rate,
                          sourceChannels);

            if (resultCode < 0 || (swr == nullptr)) {
                throw std::runtime_error("Decoder: swr_alloc_set_opts2 failed: " +
                                         avErr(resultCode));
            }
            resultCode = swr_init(swr);
            if (resultCode < 0) {
                throw std::runtime_error("Decoder: swr_init failed: " + avErr(resultCode));
            }
            logger->debug("Audio resampler initialized: source_rate={}, target_rate={}, "
                          "source_channels={}, target_channels={}",
                          codec->sample_rate, target.sampleRate, sourceChannels, target.channels);

            currentFileIdx = idx;

            logger->info("Audio file opened successfully: index={}, path='{}'", idx,
                         fileInfo.relPath);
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

    // ---------- reading and decoding frames ----------

    enum class ReceiveStatus : std::uint8_t { FrameReceived, EndOfFile, NeedInput };

    ReceiveStatus receiveFrame() {
        int resultCode = avcodec_receive_frame(codec, frame);
        if (resultCode == 0) {
            return ReceiveStatus::FrameReceived;
        }
        if (resultCode == AVERROR_EOF) {
            return ReceiveStatus::EndOfFile;
        }
        if (resultCode == AVERROR(EAGAIN)) {
            return ReceiveStatus::NeedInput;
        }

        auto logger = Logging::Get();
        logger->error("FFmpeg failed to receive decoded frame: file_index={}, error='{}'",
                      currentFileIdx, avErr(resultCode));
        throw std::runtime_error("Decoder: avcodec_receive_frame failed: " + avErr(resultCode));
    }

    void sendNextPacket() {
        // Acquire a pending audio packet (or signal EOF to the decoder).
        while (!hasPendingPkt_) {
            int resultCode = av_read_frame(fmt, pkt);
            if (resultCode == AVERROR_EOF) {
                avcodec_send_packet(codec, nullptr); // signal EOF, go back to receive
                return;
            }
            if (resultCode < 0) {
                auto logger = Logging::Get();
                logger->error("FFmpeg failed to read audio packet: file_index={}, error='{}'",
                              currentFileIdx, avErr(resultCode));
                throw std::runtime_error("Decoder: av_read_frame failed: " + avErr(resultCode));
            }
            if (pkt->stream_index != audioStreamIndex) {
                av_packet_unref(pkt);
                continue;
            }
            hasPendingPkt_ = true;
        }

        int resultCode = avcodec_send_packet(codec, pkt);
        if (resultCode == 0) {
            av_packet_unref(pkt);
            hasPendingPkt_ = false;
            return;
        }
        if (resultCode == AVERROR(EAGAIN)) {
            // Codec input buffer full: keep the packet pending so we can retry
            // after the caller has drained output via avcodec_receive_frame().
            return;
        }

        av_packet_unref(pkt);
        hasPendingPkt_ = false;
        auto logger = Logging::Get();
        logger->error("FFmpeg failed to send packet to decoder: file_index={}, error='{}'",
                      currentFileIdx, avErr(resultCode));
        throw std::runtime_error("Decoder: avcodec_send_packet failed: " + avErr(resultCode));
    }

    bool readNextFrame() {
        while (true) {
            switch (receiveFrame()) {
            case ReceiveStatus::FrameReceived:
                return true;
            case ReceiveStatus::EndOfFile:
                return false;
            case ReceiveStatus::NeedInput:
                sendNextPacket();
                break;
            }
        }
    }

    std::vector<float> convertFrame(AVFrame* audioFrame) {
        if (swr == nullptr) {
            throw std::runtime_error("Decoder: resampler not configured");
        }
        int64_t delay = swr_get_delay(swr, audioFrame->sample_rate);
        int64_t maxOut = av_rescale_rnd(delay + audioFrame->nb_samples, target.sampleRate,
                                        audioFrame->sample_rate, AV_ROUND_UP);
        if (maxOut <= 0) {
            return {};
        }
        std::vector<float> buf(static_cast<size_t>(maxOut) * target.channels);
        uint8_t* outPtr = reinterpret_cast<uint8_t*>(buf.data());
        int got = swr_convert(swr, &outPtr, static_cast<int>(maxOut),
                              const_cast<const uint8_t**>(audioFrame->extended_data),
                              audioFrame->nb_samples);
        if (got < 0) {
            auto logger = Logging::Get();

            logger->error("Audio resampling failed: file_index={}, error='{}'", currentFileIdx,
                          avErr(got));

            throw std::runtime_error("Decoder: swr_convert failed: " + avErr(got));
        }
        buf.resize(static_cast<size_t>(got) * target.channels);
        return buf;
    }

    std::vector<float> flushSwr() const {
        if (swr == nullptr) {
            return {};
        }
        int64_t maxOut = swr_get_out_samples(swr, 0);
        if (maxOut <= 0) {
            return {};
        }
        std::vector<float> buf(static_cast<size_t>(maxOut) * target.channels);
        uint8_t* outPtr = reinterpret_cast<uint8_t*>(buf.data());
        int got = swr_convert(swr, &outPtr, static_cast<int>(maxOut), nullptr, 0);
        if (got <= 0) {
            return {};
        }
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

        absTarget = std::max(absTarget, 0.0);

        if (absTarget >= totalTime_) {
            seekPastEnd(absTarget);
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

        prepareDecoderForSeek(fileIdx, offset);

        const double fileStart = bd.absoluteStartTime(fileIdx);
        const double rate = static_cast<double>(target.sampleRate) * target.channels;

        if (!exact) {
            seekInexact(fileIdx, fileStart);
        } else {
            seekExact(fileIdx, fileStart, offset, rate);
        }
    }

    void seekPastEnd(double absTarget) {
        auto logger = Logging::Get();
        logger->debug("Seek target exceeds audio duration: target={:.2f}s", absTarget);

        pending_.clear();
        closeFile();
        absPos = totalTime_;
        // Keep currentFilePos() consistent: if a file was previously open, point
        // at the last file so the reported local position is within that file's
        // duration. If we were fresh (currentFileIdx == -1) leave the sentinel
        // untouched — "no file open" is a documented state.
        if (currentFileIdx >= 0 && fileCount_ > 0) {
            currentFileIdx = fileCount_ - 1;
        }
        finished_ = true;
    }

    void prepareDecoderForSeek(int fileIdx, double offset) {
        auto logger = Logging::Get();

        pending_.clear();
        if (fileIdx != currentFileIdx || fmt == nullptr) {
            openFile(fileIdx);
        }

        const int64_t timestamp = static_cast<int64_t>(offset / av_q2d(timeBase));
        const int resultCode =
            av_seek_frame(fmt, audioStreamIndex, timestamp, AVSEEK_FLAG_BACKWARD);
        if (resultCode < 0) {
            logger->error("FFmpeg seek failed: file_index={}, target={:.2f}s, error='{}'", fileIdx,
                          offset, avErr(resultCode));
            throw std::runtime_error("Decoder: av_seek_frame failed: " + avErr(resultCode));
        }

        avcodec_flush_buffers(codec);
        if (swr_init(swr) < 0) {
            throw std::runtime_error("Decoder: swr_init after seek failed");
        }
        av_packet_unref(pkt);
        av_frame_unref(frame);
        hasPendingPkt_ = false;
        finished_ = false;
    }

    // NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
    void seekInexact(int fileIdx, double fileStart) {
        // One frame — to find out where they actually got.
        if (!readNextFrame()) {
            absPos = fileStart;
            if (fileIdx + 1 >= fileCount_) {
                finished_ = true;
            }
            return;
        }

        const double frameStart = (frame->pts != AV_NOPTS_VALUE)
                                      ? static_cast<double>(frame->pts) * av_q2d(timeBase)
                                      : 0.0;
        pending_ = convertFrame(frame);
        absPos = fileStart + frameStart;
    }

    // NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
    void seekExact(int fileIdx, double fileStart, double offset, double rate) {
        std::vector<float> buffer;
        double firstFrameStart = -1.0;
        bool reachedTarget = false;

        // Decode frames until we have enough samples to reach `offset`.
        while (readNextFrame()) {
            if (firstFrameStart < 0.0) {
                firstFrameStart = (frame->pts != AV_NOPTS_VALUE)
                                      ? static_cast<double>(frame->pts) * av_q2d(timeBase)
                                      : 0.0;
            }
            auto frameBuffer = convertFrame(frame);
            buffer.insert(buffer.end(), frameBuffer.begin(), frameBuffer.end());
            if (firstFrameStart + (static_cast<double>(buffer.size()) / rate) >= offset) {
                reachedTarget = true;
                break;
            }
        }

        if (buffer.empty() || !reachedTarget) {
            finalizePartialExactSeek(fileStart, firstFrameStart, buffer, rate);
            return;
        }
        finalizeExactSeek(fileStart, offset, rate, buffer, firstFrameStart);
    }

    void finalizePartialExactSeek(double fileStart, double firstFrameStart,
                                  std::vector<float>& buffer, double rate) {
        // EOF happened before the goal — give back what we managed to decode.
        absPos = fileStart + (firstFrameStart > 0.0 ? firstFrameStart : 0.0) +
                 (static_cast<double>(buffer.size()) / rate);
        absPos = std::min(absPos, totalTime_);

        pending_ = std::move(buffer);
        if (absPos >= totalTime_) {
            finished_ = true;
        }
    }

    // NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
    void finalizeExactSeek(double fileStart, double offset, double rate, std::vector<float>& buffer,
                           double firstFrameStart) {
        auto logger = Logging::Get();

        const double dropSeconds = std::max(offset - firstFrameStart, 0.0);

        size_t dropSamples = static_cast<size_t>(dropSeconds * rate);
        dropSamples -= dropSamples % target.channels; // align to frames
        dropSamples = std::min(dropSamples, buffer.size());

        pending_.assign(buffer.begin() + static_cast<std::ptrdiff_t>(dropSamples), buffer.end());
        absPos = fileStart + offset;
        absPos = std::min(absPos, totalTime_);

        logger->debug("Audio seek completed: file_index={}, position={:.2f}s, exact={}",
                      currentFileIdx, absPos, /* exact = */ true);
    }
    // ---------- decoding ----------

    std::vector<float> decode(double seconds) {
        if (!std::isfinite(seconds)) {
            throw std::runtime_error("Decoder: seconds must be finite");
        }
        if (seconds < 0.0) {
            throw std::runtime_error("Decoder: negative seconds");
        }

        const double rate = static_cast<double>(target.sampleRate) * target.channels;

        // static_cast<size_t>(seconds * rate) is UB once seconds * rate exceeds
        // size_t::max. Reject such requests before the cast. Using half of
        // size_t::max leaves headroom for platform-specific allocation limits
        // and guarantees the cast below is well-defined.
        const double maxSafeSeconds =
            static_cast<double>(std::numeric_limits<size_t>::max()) / 2 / rate;
        if (seconds > maxSafeSeconds) {
            throw std::runtime_error("Decoder: requested duration too large");
        }

        const size_t requestedFloats = static_cast<size_t>(seconds * rate);

        // Cap the allocation hint by what the remaining part of the book can
        // produce (+1 s slack for swr flush residue). The loop's stopping
        // condition is still `requestedFloats` — this only prevents pathological
        // reservations for requests like decodeNext(1e10) on a short book, which
        // is a common "give me the whole rest" pattern from the transcription
        // pipeline.
        const size_t remainingFloats =
            static_cast<size_t>(std::max(0.0, totalTime_ - absPos) * rate);
        const size_t reserveFloats =
            std::min(requestedFloats, remainingFloats + static_cast<size_t>(rate));

        std::vector<float> out;
        out.reserve(reserveFloats);

        while (out.size() < requestedFloats && !finished_) {
            // 1) Drain pending_ first (exact-seek residue / previous overrun)
            if (!pending_.empty()) {
                size_t need = requestedFloats - out.size();
                std::ptrdiff_t take = static_cast<std::ptrdiff_t>(std::min(need, pending_.size()));

                out.insert(out.end(), pending_.begin(), pending_.begin() + take);
                pending_.erase(pending_.begin(), pending_.begin() + take);
                continue;
            }

            // 2) Open the next file (or finish)
            if (fmt == nullptr) {
                int nextIdx = (currentFileIdx < 0) ? 0 : currentFileIdx + 1;
                if (nextIdx >= fileCount_) {
                    finished_ = true;
                    break;
                }
                openFile(nextIdx);
                continue;
            }

            // 3) Read a frame. EOF: flush swr, close, continue with the next file
            if (!readNextFrame()) {
                auto tail = flushSwr();
                if (!tail.empty()) {
                    pending_.insert(pending_.end(), tail.begin(), tail.end());
                }
                closeFile();
                continue;
            }

            // 4) Resample; emit what fits, push the remainder into pending_
            auto frameBuffer = convertFrame(frame);
            size_t need = requestedFloats - out.size();
            size_t take = std::min(need, frameBuffer.size());

            out.insert(out.end(), frameBuffer.begin(),
                       std::next(frameBuffer.begin(), static_cast<std::ptrdiff_t>(take)));
            if (take < frameBuffer.size()) {
                pending_.insert(pending_.end(),
                                frameBuffer.begin() +
                                    static_cast<std::vector<uint8_t>::difference_type>(take),
                                frameBuffer.end());
            }
        }

        double produced = static_cast<double>(out.size()) / rate;
        absPos += produced;
        absPos = std::min(absPos, totalTime_);

        if (fmt == nullptr && pending_.empty() && absPos >= totalTime_) {
            finished_ = true;
        }
        return out;
    }
};

// ============================================================
//  Public API
// ============================================================

Decoder::Decoder(AudioFilesBase& audioFilesBase, AudioTarget target)
    : impl_(std::make_unique<Impl>(audioFilesBase, target)) {}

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
    double absolutePosition = impl_->absPos;
    absolutePosition = std::max(absolutePosition, 0.0);
    absolutePosition = std::min(absolutePosition, impl_->totalTime_);
    return absolutePosition;
}

double Decoder::totalTime() const { return impl_->totalTime_; }

std::pair<int, double> Decoder::currentFilePos() const {
    if (impl_->currentFileIdx < 0) {
        return {-1, 0.0};
    }
    double start = impl_->bd.absoluteStartTime(impl_->currentFileIdx);
    double pos = impl_->absPos - start;
    pos = std::max(pos, 0.0);
    return {impl_->currentFileIdx, pos};
}
