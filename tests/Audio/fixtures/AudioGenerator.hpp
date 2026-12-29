#pragma once

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/mathematics.h>
#include <libavutil/opt.h>
#include <libavutil/samplefmt.h>
}

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <stdexcept>
#include <string>

namespace AudioTest {

inline void generateWav(const std::filesystem::path& path, double duration, int sampleRate = 44100,
                        int channels = 1, double frequency = 440.0) {
    AVFormatContext* format = nullptr;
    AVCodecContext* codec = nullptr;
    AVStream* stream = nullptr;
    AVFrame* frame = nullptr;
    AVPacket* packet = nullptr;

    auto cleanup = [&]() {
        if (packet != nullptr) {
            av_packet_free(&packet);
        }

        if (frame != nullptr) {
            av_frame_free(&frame);
        }

        if (codec != nullptr) {
            avcodec_free_context(&codec);
        }

        if (format != nullptr) {
            avformat_free_context(format);
        }
    };

    try {
        avformat_alloc_output_context2(&format, nullptr, "wav", path.string().c_str());

        if (format == nullptr) {
            throw std::runtime_error("Cannot create WAV format");
        }

        const AVCodec* encoder = avcodec_find_encoder(AV_CODEC_ID_PCM_S16LE);

        if (encoder == nullptr) {
            throw std::runtime_error("PCM encoder not found");
        }

        stream = avformat_new_stream(format, nullptr);

        if (stream == nullptr) {
            throw std::runtime_error("Cannot create stream");
        }

        codec = avcodec_alloc_context3(encoder);

        if (codec == nullptr) {
            throw std::runtime_error("Cannot allocate codec context");
        }

        codec->sample_rate = sampleRate;
        codec->sample_fmt = AV_SAMPLE_FMT_S16;
        codec->time_base = AVRational{1, sampleRate};
        codec->bit_rate = static_cast<int64_t>(sampleRate) * channels * 16;

        av_channel_layout_default(&codec->ch_layout, channels);

        if ((format->oformat->flags & AVFMT_GLOBALHEADER) != 0) {
            codec->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        }

        int rc = avcodec_open2(codec, encoder, nullptr);

        if (rc < 0) {
            throw std::runtime_error("Cannot open encoder");
        }

        rc = avcodec_parameters_from_context(stream->codecpar, codec);

        if (rc < 0) {
            throw std::runtime_error("Cannot copy codec parameters");
        }

        stream->time_base = codec->time_base;

        if ((format->oformat->flags & AVFMT_NOFILE) == 0) {
            rc = avio_open(&format->pb, path.string().c_str(), AVIO_FLAG_WRITE);

            if (rc < 0) {
                throw std::runtime_error("Cannot open output file");
            }
        }

        rc = avformat_write_header(format, nullptr);

        if (rc < 0) {
            throw std::runtime_error("Cannot write WAV header");
        }

        frame = av_frame_alloc();
        packet = av_packet_alloc();

        if ((frame == nullptr) || (packet == nullptr)) {
            throw std::runtime_error("Cannot allocate frame or packet");
        }

        frame->format = codec->sample_fmt;
        frame->sample_rate = sampleRate;
        frame->nb_samples = 1024;

        av_channel_layout_copy(&frame->ch_layout, &codec->ch_layout);

        rc = av_frame_get_buffer(frame, 0);

        if (rc < 0) {
            throw std::runtime_error("Cannot allocate frame buffer");
        }

        const int64_t totalSamples = static_cast<int64_t>(duration * sampleRate);

        int64_t generated = 0;

        auto writePackets = [&]() {
            while (true) {
                int result = avcodec_receive_packet(codec, packet);

                if (result == AVERROR(EAGAIN) || result == AVERROR_EOF) {
                    break;
                }

                if (result < 0) {
                    throw std::runtime_error("Encoder receive failed");
                }

                av_packet_rescale_ts(packet, codec->time_base, stream->time_base);

                packet->stream_index = stream->index;

                result = av_interleaved_write_frame(format, packet);

                av_packet_unref(packet);

                if (result < 0) {
                    throw std::runtime_error("Packet write failed");
                }
            }
        };

        while (generated < totalSamples) {
            const int count = static_cast<int>(std::min<int64_t>(1024, totalSamples - generated));

            rc = av_frame_make_writable(frame);

            if (rc < 0) {
                throw std::runtime_error("Frame is not writable");
            }

            frame->nb_samples = count;
            frame->pts = generated;

            auto* samples = reinterpret_cast<int16_t*>(frame->data[0]);

            for (int i = 0; i < count; ++i) {
                const double t = static_cast<double>(generated + i) / sampleRate;

                const double value = std::sin(2.0 * M_PI * frequency * t);

                const int16_t sample = static_cast<int16_t>(value * 16000.0);

                for (int ch = 0; ch < channels; ++ch) {
                    samples[i * channels + ch] = sample;
                }
            }

            rc = avcodec_send_frame(codec, frame);

            if (rc < 0) {
                throw std::runtime_error("Encoder send failed");
            }

            writePackets();

            generated += count;
        }

        avcodec_send_frame(codec, nullptr);
        writePackets();

        av_write_trailer(format);

        cleanup();
        return;
    } catch (...) {
        cleanup();
        throw;
    }
}

} // namespace AudioTest
