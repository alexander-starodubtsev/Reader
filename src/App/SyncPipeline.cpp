#include "reader/App/SyncPipeline.hpp"

#include "reader/App/LanguageDetection.hpp"
#include "reader/Audio/Decoder.hpp"
#include "reader/Logging/logging.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <filesystem>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {

constexpr double kWhisperSampleRate = 16000.0;

std::string resolveModelVersion(const SyncPipeline::Config& config) {
    if (!config.modelVersion.empty()) {
        return config.modelVersion;
    }
    if (!config.modelPath.empty()) {
        return std::filesystem::path(config.modelPath).stem().string();
    }
    return "default";
}

std::string resolveLanguageKey(const std::string& language) {
    return language.empty() ? "auto" : language;
}

SyncPipeline::TranscriberFactory checkedFactory(SyncPipeline::TranscriberFactory factory) {
    if (!factory) {
        throw std::invalid_argument("SyncPipeline: null transcriber factory");
    }
    return factory;
}

void fnvMix(std::uint64_t& hash, const std::string& value) {
    for (unsigned char c : value) {
        hash ^= static_cast<std::uint64_t>(c);
        hash *= 1099511628211ULL;
    }
    hash ^= 0x1fULL;
    hash *= 1099511628211ULL;
}

std::string fnvHex(std::uint64_t hash) {
    std::ostringstream out;
    out << std::hex << std::setw(16) << std::setfill('0') << hash;
    return out.str();
}

} // namespace

struct SyncPipeline::Impl : std::enable_shared_from_this<SyncPipeline::Impl> {
    JobScheduler& scheduler;
    BookSession& session;
    Config config;
    std::unique_ptr<TranscriberPool> ownedPool;
    TranscriberPool* pool = nullptr;
    std::string bookIdValue;
    std::string pipelineTag;
    std::string modelVersion;

    std::atomic<bool> shuttingDown{false};
    mutable std::mutex stateMutex;
    std::condition_variable jobsDone;
    std::size_t activeJobs = 0;

    mutable std::mutex fingerprintMutex;
    std::string fingerprint;

    mutable std::mutex languageMutex;

    Impl(JobScheduler& schedulerRef, BookSession& sessionRef, Config cfg,
         TranscriberFactory factory)
        : scheduler(schedulerRef), session(sessionRef), config(std::move(cfg)),
          ownedPool(std::make_unique<TranscriberPool>(std::move(factory), config.maxTranscribers)),
          pool(ownedPool.get()), bookIdValue(sessionRef.bookDir()),
          modelVersion(resolveModelVersion(config)) {
        validateConfig();
    }

    Impl(JobScheduler& schedulerRef, BookSession& sessionRef, Config cfg,
         TranscriberPool& sharedPool)
        : scheduler(schedulerRef), session(sessionRef), config(std::move(cfg)), pool(&sharedPool),
          bookIdValue(sessionRef.bookDir()), modelVersion(resolveModelVersion(config)) {
        validateConfig();
    }

    void validateConfig() {
        static std::atomic<std::uint64_t> counter{0};
        pipelineTag = "syncp" + std::to_string(counter.fetch_add(1) + 1) + ":";
        if (!std::isfinite(config.chunkSeconds) || config.chunkSeconds <= 0.0) {
            throw std::invalid_argument("SyncPipeline: chunkSeconds must be positive");
        }
        if (!std::isfinite(config.alignment.nominalAnchorSeconds) ||
            config.alignment.nominalAnchorSeconds < 0.0) {
            throw std::invalid_argument("SyncPipeline: invalid nominalAnchorSeconds");
        }
    }

    double duration() const {
        if (session.audio() == nullptr) {
            return 0.0;
        }
        return session.audioDuration();
    }

    std::int64_t lastChunk() const {
        const double total = duration();
        if (total <= 0.0) {
            return -1;
        }
        return std::max<std::int64_t>(
            0, static_cast<std::int64_t>(std::ceil(total / config.chunkSeconds)) - 1);
    }

    std::pair<double, double> bounds(std::int64_t index) const {
        const double total = duration();
        if (index < 0 || total <= 0.0) {
            return {0.0, 0.0};
        }
        const double start = static_cast<double>(index) * config.chunkSeconds;
        const double end = std::min(total, start + config.chunkSeconds);
        return {start, std::max(start, end)};
    }

    std::string computeFingerprint() {
        std::lock_guard<std::mutex> lock(fingerprintMutex);
        if (!fingerprint.empty()) {
            return fingerprint;
        }
        auto* audio = session.audio();
        if (audio == nullptr) {
            fingerprint = "noaudio";
            return fingerprint;
        }
        std::uint64_t hash = 1469598103934665603ULL;
        try {
            const auto files = audio->allFiles();
            fnvMix(hash, "files:" + std::to_string(files.size()));
            for (const auto& file : files) {
                fnvMix(hash, file.relPath);
                fnvMix(hash, std::to_string(file.size));
                fnvMix(hash, std::to_string(file.mtime));
                fnvMix(hash, std::to_string(std::llround(file.duration * 1000.0)));
            }
        } catch (...) {
            fingerprint = "unavailable";
            return fingerprint;
        }
        fingerprint = fnvHex(hash);
        return fingerprint;
    }

    std::string contentHash(double startSeconds, double endSeconds) {
        std::uint64_t hash = 1469598103934665603ULL;
        fnvMix(hash, computeFingerprint());
        fnvMix(hash, std::to_string(std::llround(startSeconds * 1000.0)));
        fnvMix(hash, std::to_string(std::llround(endSeconds * 1000.0)));
        return fnvHex(hash);
    }

    /// Resolves the per-book language: saved choice/detection first, then the
    /// global config override, then multi-position auto-detection.
    std::string effectiveLanguage() {
        std::lock_guard<std::mutex> lock(languageMutex);
        std::string language = session.loadLanguage();
        if (!language.empty()) {
            return language;
        }
        if (!config.language.empty()) {
            return config.language;
        }
        auto* audio = session.audio();
        if (audio == nullptr) {
            return {};
        }
        if (config.modelPath.empty() || !std::filesystem::exists(config.modelPath)) {
            // No real model path (e.g. a fake/injected transcriber): let the
            // transcriber use its own fallback detection.
            return {};
        }
        auto logger = Logging::Get();
        const LanguageDetectionResult detection = detectBookLanguage(*audio, config.modelPath);
        if (detection.determined && !detection.language.empty()) {
            session.saveLanguage(detection.language, "detected");
            logger->info("Auto-detected book language: '{}' (agreement={:.2f}, samples={})",
                         detection.language, detection.agreement, detection.samplesAnalyzed);
            return detection.language;
        }
        throw std::runtime_error(
            "Could not reliably determine the audiobook language; please choose it manually.");
    }

    TranscriptCacheKey cacheKey(double startSeconds, double endSeconds,
                                const std::string& language) {
        TranscriptCacheKey key;
        key.contentHash = contentHash(startSeconds, endSeconds);
        key.model = modelVersion;
        key.language = resolveLanguageKey(language);
        key.optionsHash = config.optionsHash;
        key.chunkStartSeconds = startSeconds;
        key.chunkEndSeconds = endSeconds;
        return key;
    }

    static std::vector<float> decodeRange(Decoder& decoder, double startSeconds,
                                          double endSeconds) {
        std::vector<float> samples;
        const double span = endSeconds - startSeconds;
        if (span <= 0.0) {
            return samples;
        }
        const size_t wanted = static_cast<size_t>(std::llround(span * kWhisperSampleRate));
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
            const size_t take = std::min(part.size(), wanted - samples.size());
            samples.insert(samples.end(), part.begin(),
                           part.begin() + static_cast<std::ptrdiff_t>(take));
        }
        return samples;
    }

    void processChunk(JobContext& context, Decoder& decoder, std::int64_t index) {
        const auto [startSeconds, endSeconds] = bounds(index);
        if (endSeconds <= startSeconds) {
            return;
        }
        auto& sync = session.sync();
        if (sync.coverage().isCovered(startSeconds, endSeconds, config.algorithmVersion)) {
            return;
        }

        TranscriptResult transcript;
        const std::string language = effectiveLanguage();
        const TranscriptCacheKey key = cacheKey(startSeconds, endSeconds, language);
        auto cached = sync.transcripts().get(key);
        if (cached.has_value()) {
            transcript = std::move(*cached);
        } else {
            auto samples = decodeRange(decoder, startSeconds, endSeconds);
            context.checkpoint();

            if (samples.empty()) {
                transcript.noSpeech = true;
            } else {
                auto lease = pool->acquire();
                lease->setLanguage(language);
                transcript = lease->transcribe(samples, startSeconds);
            }

            transcript.chunkStartSeconds = startSeconds;
            transcript.chunkEndSeconds = endSeconds;
            transcript.model = modelVersion;
            if (transcript.language.empty()) {
                transcript.language = resolveLanguageKey(language);
            }
            sync.transcripts().put(key, transcript);
        }

        context.checkpoint();
        AlignmentConfig alignment = config.alignment;
        alignment.algorithmVersion = config.algorithmVersion;
        alignment.modelVersion = modelVersion;
        sync.alignTranscript(transcript, alignment);
        session.notify(BookEvent{BookEventType::SyncMapChanged});
    }

    void runRange(JobContext& context, std::int64_t firstChunk, std::int64_t lastChunkIndex) {
        auto logger = Logging::Get();
        {
            std::lock_guard<std::mutex> lock(stateMutex);
            if (shuttingDown.load(std::memory_order_acquire)) {
                return;
            }
            ++activeJobs;
        }
        struct ActiveGuard {
            Impl* self;
            ~ActiveGuard() {
                std::lock_guard<std::mutex> lock(self->stateMutex);
                --self->activeJobs;
                if (self->activeJobs == 0) {
                    self->jobsDone.notify_all();
                }
            }
        } guard{this};

        if (!session.hasText()) {
            logger->warn("Sync request skipped, book has no imported text: '{}'", bookIdValue);
            return;
        }
        auto* audio = session.audio();
        if (audio == nullptr) {
            logger->warn("Sync request skipped, audio metadata unavailable: '{}'", bookIdValue);
            return;
        }

        Decoder decoder(*audio, AudioTarget::whisper());
        for (std::int64_t index = firstChunk; index <= lastChunkIndex; ++index) {
            context.checkpoint();
            const auto [startSeconds, endSeconds] = bounds(index);
            if (endSeconds <= startSeconds) {
                continue;
            }
            if (session.sync().coverage().isCovered(startSeconds, endSeconds,
                                                    config.algorithmVersion)) {
                continue;
            }
            try {
                processChunk(context, decoder, index);
            } catch (const JobCancelled&) {
                throw;
            } catch (const std::exception& e) {
                logger->error("Sync chunk failed: book='{}', chunk={}, range=[{:.2f}, {:.2f}], "
                              "error='{}'",
                              bookIdValue, index, startSeconds, endSeconds, e.what());
                try {
                    session.sync().coverage().markRange(
                        startSeconds, endSeconds, CoverageStatus::Failed, config.algorithmVersion,
                        modelVersion, e.what());
                    session.notify(BookEvent{BookEventType::SyncMapChanged});
                } catch (const std::exception& nested) {
                    logger->error("Failed to record sync failure: {}", nested.what());
                }
            }
        }
    }

    void cancelOwnJobs() {
        scheduler.cancelMatching([this](const JobInfo& info) {
            return info.bookId == bookIdValue && info.kind == "sync" &&
                   info.dedupeKey.rfind(pipelineTag, 0) == 0;
        });
    }

    void shutdown() {
        shuttingDown.store(true, std::memory_order_release);
        cancelOwnJobs();
        std::unique_lock<std::mutex> lock(stateMutex);
        jobsDone.wait(lock, [this] { return activeJobs == 0; });
    }
};

SyncPipeline::SyncPipeline(JobScheduler& scheduler, BookSession& session, Config config,
                           TranscriberFactory transcriberFactory)
    : impl_(std::make_shared<Impl>(scheduler, session, std::move(config),
                                   checkedFactory(std::move(transcriberFactory)))) {}

SyncPipeline::SyncPipeline(JobScheduler& scheduler, BookSession& session, Config config,
                           TranscriberPool& sharedPool)
    : impl_(std::make_shared<Impl>(scheduler, session, std::move(config), sharedPool)) {}

SyncPipeline::~SyncPipeline() {
    if (impl_) {
        impl_->shutdown();
    }
}

const std::string& SyncPipeline::bookId() const { return impl_->bookIdValue; }

const SyncPipeline::Config& SyncPipeline::config() const { return impl_->config; }

double SyncPipeline::audioDuration() const { return impl_->duration(); }

std::int64_t SyncPipeline::lastChunkIndex() const { return impl_->lastChunk(); }

std::pair<double, double> SyncPipeline::chunkBounds(std::int64_t chunkIndex) const {
    return impl_->bounds(chunkIndex);
}

std::string SyncPipeline::chunkContentHash(std::int64_t chunkIndex) const {
    const auto [startSeconds, endSeconds] = impl_->bounds(chunkIndex);
    return impl_->contentHash(startSeconds, endSeconds);
}

std::string SyncPipeline::audioFingerprint() const { return impl_->computeFingerprint(); }

void SyncPipeline::processRange(JobContext& context, double startSeconds, double endSeconds) {
    if (!std::isfinite(startSeconds) || !std::isfinite(endSeconds)) {
        return;
    }
    const double total = impl_->duration();
    if (total <= 0.0) {
        return;
    }
    startSeconds = std::clamp(startSeconds, 0.0, total);
    endSeconds = std::clamp(endSeconds, 0.0, total);
    if (endSeconds <= startSeconds) {
        return;
    }
    const std::int64_t lastOverall = impl_->lastChunk();
    if (lastOverall < 0) {
        return;
    }
    const double chunk = impl_->config.chunkSeconds;
    std::int64_t first = static_cast<std::int64_t>(std::floor(startSeconds / chunk + 1e-9));
    std::int64_t last =
        static_cast<std::int64_t>(std::floor(std::max(startSeconds, endSeconds - 1e-9) / chunk));
    first = std::clamp<std::int64_t>(first, 0, lastOverall);
    last = std::clamp<std::int64_t>(last, first, lastOverall);
    if (impl_->bounds(last).second <= impl_->bounds(last).first) {
        return;
    }
    impl_->runRange(context, first, last);
}

JobId SyncPipeline::requestRange(double startSeconds, double endSeconds, JobPriority priority) {
    if (!std::isfinite(startSeconds) || !std::isfinite(endSeconds)) {
        return 0;
    }
    const double total = impl_->duration();
    if (total <= 0.0) {
        return 0;
    }
    startSeconds = std::clamp(startSeconds, 0.0, total);
    endSeconds = std::clamp(endSeconds, 0.0, total);
    if (endSeconds <= startSeconds) {
        return 0;
    }

    const std::int64_t lastOverall = impl_->lastChunk();
    if (lastOverall < 0) {
        return 0;
    }
    const double chunk = impl_->config.chunkSeconds;
    std::int64_t first = static_cast<std::int64_t>(std::floor(startSeconds / chunk + 1e-9));
    std::int64_t last =
        static_cast<std::int64_t>(std::floor(std::max(startSeconds, endSeconds - 1e-9) / chunk));
    first = std::clamp<std::int64_t>(first, 0, lastOverall);
    last = std::clamp<std::int64_t>(last, first, lastOverall);
    if (impl_->bounds(last).second <= impl_->bounds(last).first) {
        return 0;
    }

    auto self = impl_;
    JobSpec spec;
    spec.bookId = self->bookIdValue;
    spec.kind = "sync";
    spec.dedupeKey =
        self->pipelineTag + "chunks:" + std::to_string(first) + "-" + std::to_string(last);
    spec.priority = priority;
    spec.task = [self, first, last](JobContext& context) { self->runRange(context, first, last); };
    return self->scheduler.submit(std::move(spec));
}

JobId SyncPipeline::requestAround(double centerSeconds, int chunksBehind, int chunksAhead,
                                  JobPriority priority) {
    if (!std::isfinite(centerSeconds)) {
        return 0;
    }
    const std::int64_t lastOverall = impl_->lastChunk();
    if (lastOverall < 0) {
        return 0;
    }
    const double chunk = impl_->config.chunkSeconds;
    const double clampedCenter =
        std::clamp(centerSeconds, 0.0, std::max(0.0, impl_->duration() - 1e-9));
    const std::int64_t current = std::clamp<std::int64_t>(
        static_cast<std::int64_t>(std::floor(clampedCenter / chunk + 1e-9)), 0, lastOverall);
    const std::int64_t behind = std::max(0, chunksBehind);
    const std::int64_t ahead = std::max(0, chunksAhead);
    const std::int64_t first = std::max<std::int64_t>(0, current - behind);
    const std::int64_t last = std::min<std::int64_t>(lastOverall, current + ahead);
    if (last < first) {
        return 0;
    }
    const auto firstBounds = impl_->bounds(first);
    const auto lastBounds = impl_->bounds(last);
    return requestRange(firstBounds.first, lastBounds.second, priority);
}

std::size_t SyncPipeline::cancelAll() {
    std::size_t affected = 0;
    impl_->scheduler.cancelMatching([this, &affected](const JobInfo& info) {
        const bool match = info.bookId == impl_->bookIdValue && info.kind == "sync" &&
                           info.dedupeKey.rfind(impl_->pipelineTag, 0) == 0;
        if (match) {
            ++affected;
        }
        return match;
    });
    return affected;
}
