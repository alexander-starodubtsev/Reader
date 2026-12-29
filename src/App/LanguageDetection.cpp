#include "reader/App/LanguageDetection.hpp"

#include "reader/Audio/AudioFilesBase.hpp"
#include "reader/Audio/Decoder.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace {

constexpr double kWhisperSampleRate = 16000.0;
constexpr double kExcerptSeconds = 8.0;
constexpr std::size_t kMaxSamples = 10;

// Bit-reversal order so the first 3 excerpts span the book, and later
// excerpts fill the gaps between them.
constexpr double kPositions[kMaxSamples] = {
    0.5, 0.25, 0.75, 0.125, 0.875, 0.375, 0.625, 0.0625, 0.9375, 0.3125,
};

std::vector<float> decodeRange(Decoder& decoder, double startSeconds, double endSeconds) {
    std::vector<float> samples;
    const double span = endSeconds - startSeconds;
    if (span <= 0.0) {
        return samples;
    }
    const std::size_t wanted = static_cast<std::size_t>(std::llround(span * kWhisperSampleRate));
    if (wanted == 0) {
        return samples;
    }
    samples.reserve(wanted);
    decoder.seekTo(startSeconds);
    while (samples.size() < wanted && !decoder.finished()) {
        const double remainingSeconds =
            static_cast<double>(wanted - samples.size()) / kWhisperSampleRate;
        auto part = decoder.decodeNext(remainingSeconds);
        if (part.empty()) {
            break;
        }
        const std::size_t take = std::min(part.size(), wanted - samples.size());
        samples.insert(samples.end(), part.begin(),
                       part.begin() + static_cast<std::ptrdiff_t>(take));
    }
    return samples;
}

} // namespace

LanguageDetectionResult detectBookLanguage(AudioFilesBase& audio, const std::string& modelPath) {
    const double total = audio.totalSeconds();
    if (total <= 0.0) {
        return {};
    }

    const double excerpt = std::min(kExcerptSeconds, std::max(0.5, total));
    // Avoid the opening minute on long books: it is often music/intro.
    const double margin = total > 120.0 ? std::min(60.0, total * 0.25) : total * 0.05;
    const double regionStart = std::min(margin, std::max(0.0, total - excerpt));
    const double regionEnd = std::max(regionStart, total - excerpt);
    const double span = regionEnd - regionStart;

    Decoder decoder(audio, AudioTarget::whisper());
    std::vector<std::vector<float>> excerpts;
    excerpts.reserve(kMaxSamples);
    for (std::size_t i = 0; i < kMaxSamples; ++i) {
        const double start = regionStart + kPositions[i] * span;
        const double end = std::min(total, start + excerpt);
        auto samples = decodeRange(decoder, start, end);
        if (!samples.empty()) {
            excerpts.push_back(std::move(samples));
        }
    }
    if (excerpts.empty()) {
        return {};
    }

    AudioTranscriber transcriber(modelPath);
    return transcriber.detectLanguage(excerpts);
}
