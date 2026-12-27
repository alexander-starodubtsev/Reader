#include "reader/Audio/AudioTranscriber.hpp"
#include "reader/Logging/logging.hpp"
#include "whisper.h"

#include <algorithm>
#include <cctype>
#include <stdexcept>
#include <thread>

namespace {

/// Chooses a sensible thread count for Whisper (capped at 4).
int whisperThreads() {
    const int hw = static_cast<int>(std::thread::hardware_concurrency());
    return std::min(4, (hw <= 0 ? 1 : hw));
}

/// Returns a lowercased copy of @p s (ASCII only — sufficient for lang codes).
std::string toLowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

/// Validates a language code. Returns the normalized (lowercase) code,
/// or an empty string for "reset to auto-detect".
/// @throws std::invalid_argument for unknown non-empty codes.
std::string normalizeLanguage(const std::string& language) {
    if (language.empty()) {
        return {};
    }
    std::string code = toLowerAscii(language);
    if (whisper_lang_id(code.c_str()) < 0) {
        throw std::invalid_argument("Unknown Whisper language code: '" + language + "'");
    }
    return code;
}

} // namespace

class AudioTranscriber::Impl {
  public:
    whisper_context* ctx = nullptr;
    std::string modelPath;

    /// Current language (ISO-639-1). Empty = not yet determined /
    /// auto-detection pending on the next transcribeSamples() call.
    std::string language;

    explicit Impl(const std::string& modelPath) : modelPath(modelPath) {
        auto logger = Logging::Get();

        logger->info("Initializing Whisper model: path='{}'", modelPath);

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

    /// Runs Whisper's language-detection head over @p samples and returns
    /// the detected ISO-639-1 code, or throws on failure.
    std::string detectLanguage(const std::vector<float>& samples) const {
        auto logger = Logging::Get();
        const int threads = whisperThreads();

        if (whisper_pcm_to_mel(ctx, samples.data(), static_cast<int>(samples.size()), threads) !=
            0) {
            logger->error("Failed to compute mel spectrogram: samples={}", samples.size());
            throw std::runtime_error("Failed to compute mel spectrogram for language detection.");
        }

        const int lang_id = whisper_lang_auto_detect(ctx,
                                                     /*offset_ms=*/0, threads,
                                                     /*lang_probs=*/nullptr);

        if (lang_id < 0) {
            logger->error("Whisper language detection failed");
            throw std::runtime_error("Failed to detect audio language.");
        }

        const char* lang_str = whisper_lang_str(lang_id);
        return (lang_str != nullptr) ? std::string(lang_str) : std::string();
    }
    /// Ensures the active language is known, auto-detecting on first use.
    void ensureLanguage(const std::vector<float>& samples) {
        if (!language.empty()) {
            return;
        }
        auto logger = Logging::Get();
        const std::string detected = detectLanguage(samples);
        if (detected.empty()) {
            throw std::runtime_error("Language auto-detection returned empty result.");
        }
        language = detected;
        logger->info("Auto-detected language: '{}'", language);
    }

    /// Runs Whisper with the shared decoding configuration. When
    /// @p detailed is true, segment/token timestamps are requested.
    void runFull(const std::vector<float>& samples, bool detailed) {
        auto logger = Logging::Get();

        whisper_full_params params = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
        params.greedy.best_of = 1;
        params.temperature = 0.0F;
        params.temperature_inc = 0.0F;
        params.translate = false;
        params.no_context = true;
        params.no_timestamps = !detailed;
        params.print_progress = false;
        params.print_realtime = false;
        params.print_timestamps = false;
        params.print_special = false;
        params.token_timestamps = detailed;
        params.tdrz_enable = false;
        params.n_threads = whisperThreads();

        // `language` outlives whisper_full(), so the raw pointer stays valid.
        params.language = language.c_str();
        params.detect_language = false;

        if (whisper_full(ctx, params, samples.data(), static_cast<int>(samples.size())) != 0) {
            logger->error(
                "Whisper transcription failed: samples={}, sample_rate=16000, language='{}'",
                samples.size(), language);
            throw std::runtime_error("Failed to process audio samples through Whisper.");
        }
    }
};

AudioTranscriber::AudioTranscriber(const std::string& modelPath)
    : pImpl(std::make_unique<Impl>(modelPath)) {}

AudioTranscriber::~AudioTranscriber() = default;

std::string AudioTranscriber::getLanguage() const { return pImpl->language; }

void AudioTranscriber::changeLanguage(const std::string& language) {
    auto logger = Logging::Get();

    if (language.empty()) {
        logger->info("Language override cleared; will auto-detect on next transcription");
        pImpl->language.clear();
        return;
    }

    pImpl->language = normalizeLanguage(language);
    logger->info("Language set manually: '{}'", pImpl->language);
}

std::string AudioTranscriber::transcribeSamples(const std::vector<float>& samples) {
    if (samples.empty()) {
        return "";
    }

    pImpl->ensureLanguage(samples);
    pImpl->runFull(samples, /*detailed=*/false);

    std::string result;
    const int n_segments = whisper_full_n_segments(pImpl->ctx);
    for (int i = 0; i < n_segments; ++i) {
        result += whisper_full_get_segment_text(pImpl->ctx, i);
    }

    return result;
}

TranscriptResult AudioTranscriber::transcribeSamplesDetailed(const std::vector<float>& samples,
                                                             double chunkStartSeconds) {
    TranscriptResult result;
    result.language = pImpl->language;
    result.model = pImpl->modelPath;
    result.chunkStartSeconds = chunkStartSeconds;

    if (samples.empty()) {
        result.chunkEndSeconds = chunkStartSeconds;
        result.noSpeech = true;
        return result;
    }

    pImpl->ensureLanguage(samples);
    result.language = pImpl->language;
    pImpl->runFull(samples, /*detailed=*/true);

    const int n_segments = whisper_full_n_segments(pImpl->ctx);
    double maxEnd = chunkStartSeconds;
    for (int i = 0; i < n_segments; ++i) {
        const char* rawText = whisper_full_get_segment_text(pImpl->ctx, i);
        const double t0 = static_cast<double>(whisper_full_get_segment_t0(pImpl->ctx, i)) / 100.0 +
                          chunkStartSeconds;
        const double t1 = static_cast<double>(whisper_full_get_segment_t1(pImpl->ctx, i)) / 100.0 +
                          chunkStartSeconds;

        TranscriptSegment segment;
        segment.startSeconds = t0;
        segment.endSeconds = std::max(t0, t1);
        segment.text = rawText != nullptr ? rawText : "";
        maxEnd = std::max(maxEnd, segment.endSeconds);

        const int n_tokens = whisper_full_n_tokens(pImpl->ctx, i);
        for (int j = 0; j < n_tokens; ++j) {
            const char* rawToken = whisper_full_get_token_text(pImpl->ctx, i, j);
            if (rawToken == nullptr) {
                continue;
            }
            std::string tokenText = rawToken;
            // Skip Whisper special/control tokens.
            if (tokenText.empty() || tokenText[0] == '[' || tokenText.rfind("<|", 0) == 0) {
                continue;
            }
            const auto trimmedStart = tokenText.find_first_not_of(" \t\r\n");
            if (trimmedStart == std::string::npos) {
                continue;
            }
            const auto trimmedEnd = tokenText.find_last_not_of(" \t\r\n");
            tokenText = tokenText.substr(trimmedStart, trimmedEnd - trimmedStart + 1);

            const whisper_token_data tokenData = whisper_full_get_token_data(pImpl->ctx, i, j);
            TranscriptWord word;
            word.startSeconds =
                std::max(0.0, static_cast<double>(tokenData.t0) / 100.0) + chunkStartSeconds;
            word.endSeconds = std::max(
                word.startSeconds, static_cast<double>(tokenData.t1) / 100.0 + chunkStartSeconds);
            word.text = std::move(tokenText);
            word.confidence = tokenData.p;
            segment.words.push_back(std::move(word));
        }
        result.segments.push_back(std::move(segment));
    }
    result.chunkEndSeconds = maxEnd;
    if (result.segments.empty()) {
        result.noSpeech = true;
    }
    return result;
}
