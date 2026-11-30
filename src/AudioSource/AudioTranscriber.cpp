#include "reader/audio/AudioTranscriber.hpp"
#include "whisper.h"
#include <stdexcept>
#include <thread>

class AudioTranscriber::Impl {
  public:
    whisper_context* ctx = nullptr;

    explicit Impl(const std::string& modelPath) {
        // Use modern parameters initialization to avoid deprecation warnings
        struct whisper_context_params cparams = whisper_context_default_params();

        cparams.use_gpu = true;

        ctx = whisper_init_from_file_with_params(modelPath.c_str(), cparams);

        if (!ctx) {
            // Fallback to legacy init if needed
            ctx = whisper_init_from_file(modelPath.c_str());
        }

        if (!ctx) {
            throw std::runtime_error("Failed to initialize Whisper model from: " + modelPath);
        }
    }

    ~Impl() {
        if (ctx) {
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
    params.print_realtime = false;
    params.print_progress = false;
    params.print_timestamps = false;

    params.language = "ru";
    params.detect_language = false;
    params.translate = false;

    params.n_threads = std::min(4, static_cast<int>(std::thread::hardware_concurrency()));

    if (whisper_full(pImpl->ctx, params, samples.data(), samples.size()) != 0) {
        throw std::runtime_error("Failed to process audio samples through Whisper.");
    }

    std::string result;
    const int n_segments = whisper_full_n_segments(pImpl->ctx);
    for (int i = 0; i < n_segments; ++i) {
        result += whisper_full_get_segment_text(pImpl->ctx, i);
    }

    return result;
}

std::string AudioTranscriber::transcribeFile(const std::string& filePath) { return ""; }
