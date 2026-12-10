#include "reader/Audio/AudioTranscriber.hpp"
#include "reader/Logging/logging.hpp"
#include "whisper.h"
#include <stdexcept>
#include <thread>

class AudioTranscriber::Impl {
  public:
    whisper_context* ctx = nullptr;

    explicit Impl(const std::string& modelPath) {
        auto logger = Logging::Get();

        logger->info("Initializing Whisper model: path='{}'", modelPath);

        // Use modern parameters initialization to avoid deprecation warnings
        struct whisper_context_params cparams = whisper_context_default_params();

        cparams.use_gpu = true;
        cparams.flash_attn = true;
        cparams.gpu_device = 0;

        ctx = whisper_init_from_file_with_params(modelPath.c_str(), cparams);

        if (ctx == nullptr) {
            logger->error("Failed to initialize Whisper model: path='{}'", modelPath);

            throw std::runtime_error("Failed to initialize Whisper model from: " + modelPath);
        }

        logger->info("Whisper model initialized successfully");
    }

    ~Impl() {
        if (ctx != nullptr) {
            whisper_free(ctx);
        }
    }
};

AudioTranscriber::AudioTranscriber(const std::string& modelPath)
    : pImpl(std::make_unique<Impl>(modelPath)) {}

AudioTranscriber::~AudioTranscriber() = default;

std::string AudioTranscriber::transcribeSamples(const std::vector<float>& samples) {
    if (samples.empty()) {
        return "";
    }

    whisper_full_params params = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
    params.greedy.best_of = 1;
    params.temperature = 0.0F;
    params.temperature_inc = 0.0F;

    params.language = "ru";
    params.detect_language = false;
    params.translate = false;

    params.no_context = true;
    params.no_timestamps = true;

    params.print_progress = false;
    params.print_realtime = false;
    params.print_timestamps = false;
    params.print_special = false;

    params.token_timestamps = false;
    params.tdrz_enable = false;

    int threads = static_cast<int>(std::thread::hardware_concurrency());
    params.n_threads = std::min(4, (threads <= 0 ? 1 : threads));

    if (whisper_full(pImpl->ctx, params, samples.data(), (int)samples.size()) != 0) {
        auto logger = Logging::Get();

        logger->error("Whisper transcription failed: samples={}, sample_rate=16000",
                      samples.size());

        throw std::runtime_error("Failed to process audio samples through Whisper.");
    }

    std::string result;
    const int n_segments = whisper_full_n_segments(pImpl->ctx);
    for (int i = 0; i < n_segments; ++i) {
        result += whisper_full_get_segment_text(pImpl->ctx, i);
    }

    return result;
}
