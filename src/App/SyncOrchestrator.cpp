#include "reader/App/SyncOrchestrator.hpp"

#include "reader/Logging/logging.hpp"
#include "reader/Sync/SentenceIndex.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {

constexpr double kEpsilon = 1e-6;

int64_t chunkCountFor(double totalSeconds, double chunkSeconds) {
    if (totalSeconds <= 0.0 || chunkSeconds <= 0.0) {
        return 0;
    }
    return static_cast<int64_t>(std::ceil(totalSeconds / chunkSeconds));
}

std::pair<double, double> chunkBounds(double totalSeconds, double chunkSeconds, int64_t index) {
    if (index < 0 || totalSeconds <= 0.0 || chunkSeconds <= 0.0) {
        return {0.0, 0.0};
    }
    const double start = static_cast<double>(index) * chunkSeconds;
    const double end = std::min(totalSeconds, start + chunkSeconds);
    return {start, std::max(start, end)};
}

struct CoverageView {
    std::vector<std::uint8_t> covered;
    std::vector<std::uint8_t> exhausted;
    bool hasFailure = false;
    double coveredSeconds = 0.0;
};

CoverageView analyzeCoverage(const std::vector<CoverageRange>& ranges, double totalSeconds,
                             double chunkSeconds, int64_t chunkCount, int algorithmVersion,
                             int maxRetries) {
    CoverageView view;
    view.covered.assign(static_cast<size_t>(std::max<int64_t>(0, chunkCount)), 0);
    view.exhausted.assign(static_cast<size_t>(std::max<int64_t>(0, chunkCount)), 0);

    for (int64_t i = 0; i < chunkCount; ++i) {
        const auto [start, end] = chunkBounds(totalSeconds, chunkSeconds, i);
        if (end <= start) {
            continue;
        }
        bool covered = false;
        bool failed = false;
        int maxRetryCount = 0;
        for (const auto& range : ranges) {
            if (range.algorithmVersion != algorithmVersion) {
                continue;
            }
            const bool contains =
                range.startSeconds <= start + kEpsilon && range.endSeconds >= end - kEpsilon;
            if (range.status == CoverageStatus::Processed) {
                if (contains) {
                    covered = true;
                }
                continue;
            }
            const bool overlaps =
                range.startSeconds < end - kEpsilon && range.endSeconds > start + kEpsilon;
            if (overlaps) {
                failed = true;
                maxRetryCount = std::max(maxRetryCount, range.retryCount);
            }
        }
        if (covered) {
            view.covered[static_cast<size_t>(i)] = 1;
            view.coveredSeconds += (end - start);
        } else if (failed) {
            view.hasFailure = true;
            if (maxRetryCount >= maxRetries) {
                view.exhausted[static_cast<size_t>(i)] = 1;
            }
        }
    }
    return view;
}

} // namespace

struct SyncOrchestrator::Impl : std::enable_shared_from_this<SyncOrchestrator::Impl> {
    struct InFlight {
        std::uint64_t token = 0;
        JobId jobId = 0;
        JobPriority priority = JobPriority::P2CurrentRest;
    };

    struct BookState {
        BookId id;
        BookSession* session = nullptr;
        std::shared_ptr<SyncPipeline> pipeline;
        SentenceIndex sentenceIndex;
        std::map<int64_t, InFlight> inflight;
        bool detached = false;
        bool paused = false;
        int active = 0;
        int sessionListenerId = 0;
        SyncProgress lastEmitted;
        bool hasEmitted = false;
    };

    JobScheduler& scheduler;
    OrchestratorConfig config;
    std::unique_ptr<TranscriberPool> pool;
    std::string tag;

    mutable std::mutex mutex;
    std::condition_variable activeDone;
    std::map<BookId, std::shared_ptr<BookState>> books;
    std::map<int, Listener> listeners;
    int nextListenerId = 1;
    std::uint64_t nextToken = 1;
    std::size_t activeJobs = 0;
    bool shuttingDown = false;
    bool backgroundEnabled = true;
    PlatformPowerState powerState;
    std::optional<Focus> focus;

    Impl(JobScheduler& schedulerRef, OrchestratorConfig cfg, TranscriberFactory factory)
        : scheduler(schedulerRef), config(std::move(cfg)) {
        if (!factory) {
            throw std::invalid_argument("SyncOrchestrator: null transcriber factory");
        }
        std::size_t contexts = config.maxTranscribers;
        if (contexts == 0) {
            contexts = config.sync.maxTranscribers;
        }
        if (contexts == 0) {
            contexts = 1;
        }
        pool = std::make_unique<TranscriberPool>(std::move(factory), contexts);
        static std::atomic<std::uint64_t> counter{0};
        tag = "orch" + std::to_string(counter.fetch_add(1) + 1) + ":";
    }

    static double bookDuration(const BookState& state) {
        if (state.session == nullptr || state.session->audio() == nullptr) {
            return 0.0;
        }
        return state.session->audioDuration();
    }

    bool isAvailable(const BookState& state) const {
        return state.session != nullptr && state.session->hasText() &&
               state.session->audio() != nullptr && bookDuration(state) > 0.0;
    }

    static double progressFraction(const SyncProgress& progress) {
        if (progress.complete) {
            return 1.0;
        }
        return std::clamp(progress.fraction, 0.0, 1.0);
    }

    bool powerAllowsBackgroundLocked() const {
        if (!config.gateBackgroundOnPower) {
            return true;
        }
        if (powerState.lowPowerMode) {
            return false;
        }
        if (powerState.source == PowerSource::Battery) {
            return powerState.idle;
        }
        return true;
    }

    bool backgroundActiveLocked() const {
        return backgroundEnabled && powerAllowsBackgroundLocked();
    }

    void checkInvalidationLocked(BookState& state) const {
        if (state.session == nullptr || state.pipeline == nullptr) {
            return;
        }
        std::string textHash;
        if (const auto doc = state.session->document()) {
            textHash = doc->contentHash;
        }
        std::string audioFp;
        if (state.session->audio() != nullptr) {
            audioFp = state.pipeline->audioFingerprint();
        }
        const std::string signature = audioFp + "|" + config.sync.modelVersion + "|" +
                                      config.sync.language + "|" + state.session->loadLanguage() +
                                      "|" + textHash;
        const std::string key =
            "orchestrator.signature:" + std::to_string(config.sync.algorithmVersion);
        auto& coverage = state.session->sync().coverage();
        const std::string previous = coverage.state(key);
        if (!previous.empty() && previous != signature) {
            state.session->sync().anchors().clear();
            coverage.clear();
        }
        if (previous != signature) {
            coverage.setState(key, signature);
        }
    }

    SyncProgress computeProgressLocked(const BookState& state) const {
        SyncProgress progress;
        if (state.session != nullptr && state.session->audio() != nullptr) {
            progress.totalSeconds = bookDuration(state);
        }
        if (state.session == nullptr || !isAvailable(state)) {
            progress.state = SyncState::Unavailable;
            progress.pendingJobs = static_cast<int>(state.inflight.size());
            return progress;
        }

        const double duration = progress.totalSeconds;
        const double chunkSeconds = config.sync.chunkSeconds;
        const int64_t chunks = chunkCountFor(duration, chunkSeconds);
        const auto ranges = state.session->sync().coverage().ranges();
        const CoverageView view =
            analyzeCoverage(ranges, duration, chunkSeconds, chunks, config.sync.algorithmVersion,
                            config.maxChunkRetries);
        progress.coveredSeconds = view.coveredSeconds;
        progress.fraction =
            duration > 0.0 ? std::clamp(view.coveredSeconds / duration, 0.0, 1.0) : 0.0;
        progress.pendingJobs = static_cast<int>(state.inflight.size());
        const bool allCovered =
            chunks > 0 && std::all_of(view.covered.begin(), view.covered.end(),
                                      [](std::uint8_t value) { return value != 0; });
        progress.complete = allCovered;
        if (allCovered) {
            progress.fraction = 1.0;
            progress.state = SyncState::Complete;
        } else if (!state.inflight.empty()) {
            progress.state = SyncState::Working;
        } else if (view.hasFailure) {
            progress.state = SyncState::Degraded;
        } else {
            progress.state = SyncState::Idle;
        }
        return progress;
    }

    void collectProgressEventsLocked(std::vector<OrchestratorEvent>& events) {
        for (auto& [id, state] : books) {
            const SyncProgress progress = computeProgressLocked(*state);
            bool changed = !state->hasEmitted;
            if (!changed) {
                changed = progress.state != state->lastEmitted.state ||
                          progress.complete != state->lastEmitted.complete ||
                          std::fabs(progressFraction(progress) -
                                    progressFraction(state->lastEmitted)) >= 0.01;
            }
            if (!changed) {
                continue;
            }
            OrchestratorEvent event;
            event.book = id;
            event.progress = progress;
            if (progress.complete && !state->lastEmitted.complete) {
                event.type = OrchestratorEvent::Type::BookCompleted;
            } else if (progress.state == SyncState::Degraded &&
                       state->lastEmitted.state != SyncState::Degraded) {
                event.type = OrchestratorEvent::Type::BookDegraded;
            } else {
                event.type = OrchestratorEvent::Type::Progress;
            }
            state->lastEmitted = progress;
            state->hasEmitted = true;
            events.push_back(std::move(event));
        }
    }

    double expectedAudioLocked(const Focus& current, BookState& state) const {
        const double duration = bookDuration(state);
        if (current.mode == ReadingMode::Audio) {
            return std::isfinite(current.audioSeconds)
                       ? std::clamp(current.audioSeconds, 0.0, std::max(0.0, duration))
                       : 0.0;
        }
        if (state.session == nullptr) {
            return 0.0;
        }
        if (const auto mapped = state.session->textToAudio(current.textPosition, true);
            mapped.has_value()) {
            return *mapped;
        }
        const auto doc = state.session->document();
        if (!doc.has_value() || duration <= 0.0) {
            return 0.0;
        }
        double fraction = 0.0;
        if (doc->tokenCount > 0 && current.textPosition.globalTokenIndex >= 0) {
            int64_t token = current.textPosition.globalTokenIndex;
            if (const auto snapped = state.sentenceIndex.snapToken(token)) {
                token = *snapped;
            }
            fraction = static_cast<double>(token) / static_cast<double>(doc->tokenCount);
        } else if (doc->displayLength > 0 && current.textPosition.charOffset > 0) {
            fraction = static_cast<double>(current.textPosition.charOffset) /
                       static_cast<double>(doc->displayLength);
        }
        return std::clamp(fraction, 0.0, 1.0) * duration;
    }

    static void addDesired(std::map<BookId, std::map<int64_t, JobPriority>>& desired,
                           const BookId& book, int64_t chunk, JobPriority priority) {
        auto& bookDesired = desired[book];
        auto it = bookDesired.find(chunk);
        if (it == bookDesired.end() || priority < it->second) {
            bookDesired[chunk] = priority;
        }
    }

    bool submitJobLocked(const std::shared_ptr<BookState>& state, int64_t chunk,
                         JobPriority priority) {
        if (state->detached || shuttingDown) {
            return false;
        }
        const double duration = bookDuration(*state);
        const auto [start, end] = chunkBounds(duration, config.sync.chunkSeconds, chunk);
        if (end <= start) {
            return false;
        }
        const std::uint64_t token = nextToken++;
        const BookId bookId = state->id;
        auto self = shared_from_this();

        state->inflight[chunk] = InFlight{token, 0, priority};

        JobSpec spec;
        spec.bookId = bookId;
        spec.kind = "sync";
        spec.dedupeKey = tag + "chunk:" + std::to_string(chunk);
        spec.priority = priority;
        spec.task = [self, state, chunk, token, start, end](JobContext& context) {
            {
                std::lock_guard<std::mutex> lock(self->mutex);
                if (self->shuttingDown || state->detached) {
                    return;
                }
                ++state->active;
                ++self->activeJobs;
            }
            struct Guard {
                std::shared_ptr<Impl> self;
                std::shared_ptr<BookState> state;
                ~Guard() {
                    std::lock_guard<std::mutex> lock(self->mutex);
                    --state->active;
                    --self->activeJobs;
                    if (state->active == 0 || self->activeJobs == 0) {
                        self->activeDone.notify_all();
                    }
                }
            } guard{self, state};
            try {
                state->pipeline->processRange(context, start, end);
            } catch (...) {
                self->finishJob(state, chunk, token);
                throw;
            }
            self->finishJob(state, chunk, token);
        };

        const JobId id = scheduler.submit(std::move(spec));
        if (id == 0) {
            auto it = state->inflight.find(chunk);
            if (it != state->inflight.end() && it->second.token == token) {
                state->inflight.erase(it);
            }
            return false;
        }
        auto it = state->inflight.find(chunk);
        if (it != state->inflight.end() && it->second.token == token) {
            it->second.jobId = id;
        }
        return true;
    }

    void replanLocked(std::vector<OrchestratorEvent>& events) {
        if (shuttingDown) {
            return;
        }

        const bool backgroundActive = backgroundActiveLocked();
        std::map<BookId, std::map<int64_t, JobPriority>> desired;

        // Refresh availability/coverage summaries for all books.
        std::map<BookId, CoverageView> coverageViews;
        std::map<BookId, int64_t> chunkCounts;
        for (auto& [id, state] : books) {
            if (!isAvailable(*state) || state->paused) {
                continue;
            }
            const double duration = bookDuration(*state);
            const double chunkSeconds = config.sync.chunkSeconds;
            const int64_t count = chunkCountFor(duration, chunkSeconds);
            chunkCounts[id] = count;
            const auto ranges = state->session->sync().coverage().ranges();
            coverageViews[id] =
                analyzeCoverage(ranges, duration, chunkSeconds, count, config.sync.algorithmVersion,
                                config.maxChunkRetries);
        }

        bool focusBookHasWork = false;
        if (focus.has_value()) {
            auto kit = books.find(focus->book);
            if (kit != books.end() && coverageViews.contains(focus->book)) {
                auto& state = *kit->second;
                const int64_t count = chunkCounts[focus->book];
                const CoverageView& view = coverageViews[focus->book];
                if (count > 0) {
                    const double focusTime = expectedAudioLocked(*focus, state);
                    int64_t focusChunk = static_cast<int64_t>(
                        std::floor(focusTime / config.sync.chunkSeconds + 1e-9));
                    focusChunk = std::clamp<int64_t>(focusChunk, 0, count - 1);

                    auto canRun = [&](int64_t chunk) {
                        return view.covered[static_cast<size_t>(chunk)] == 0 &&
                               view.exhausted[static_cast<size_t>(chunk)] == 0;
                    };
                    if (canRun(focusChunk)) {
                        addDesired(desired, focus->book, focusChunk, JobPriority::P0UserImmediate);
                    }
                    const int64_t ahead = static_cast<int64_t>(std::ceil(
                        std::max(0.0, config.prefetchAheadSeconds) / config.sync.chunkSeconds));
                    const int64_t behind = static_cast<int64_t>(std::ceil(
                        std::max(0.0, config.prefetchBehindSeconds) / config.sync.chunkSeconds));
                    for (int64_t i = 1; i <= std::max(ahead, behind); ++i) {
                        if (i <= ahead) {
                            const int64_t chunk = focusChunk + i;
                            if (chunk < count && canRun(chunk)) {
                                addDesired(desired, focus->book, chunk, JobPriority::P1CurrentNear);
                            }
                        }
                        if (i <= behind) {
                            const int64_t chunk = focusChunk - i;
                            if (chunk >= 0 && canRun(chunk)) {
                                addDesired(desired, focus->book, chunk, JobPriority::P1CurrentNear);
                            }
                        }
                    }
                    if (backgroundActive) {
                        for (int64_t chunk = 0; chunk < count; ++chunk) {
                            if (canRun(chunk)) {
                                addDesired(desired, focus->book, chunk, JobPriority::P2CurrentRest);
                            }
                        }
                    }
                    focusBookHasWork = !desired[focus->book].empty();
                }
            }
        }

        // Only use spare/background capacity for other books once the focused
        // book has no outstanding P0-P2 work (or there is no focus).
        if (backgroundActive && config.processOtherBooksWhenIdle &&
            (!focus.has_value() || !focusBookHasWork)) {
            std::map<BookId, std::vector<int64_t>> pendingByBook;
            for (const auto& [id, state] : books) {
                if (focus.has_value() && id == focus->book) {
                    continue;
                }
                auto viewIt = coverageViews.find(id);
                auto countIt = chunkCounts.find(id);
                if (viewIt == coverageViews.end() || countIt == chunkCounts.end()) {
                    continue;
                }
                std::vector<int64_t> missing;
                for (int64_t chunk = 0; chunk < countIt->second; ++chunk) {
                    if (viewIt->second.covered[static_cast<size_t>(chunk)] == 0 &&
                        viewIt->second.exhausted[static_cast<size_t>(chunk)] == 0) {
                        missing.push_back(chunk);
                    }
                }
                if (!missing.empty()) {
                    pendingByBook.emplace(id, std::move(missing));
                }
            }
            // Round-robin across books so one idle book cannot monopolize P3.
            size_t index = 0;
            bool any = true;
            while (any) {
                any = false;
                for (auto& [id, pending] : pendingByBook) {
                    if (index < pending.size()) {
                        addDesired(desired, id, pending[index], JobPriority::P3OtherBooks);
                        any = true;
                    }
                }
                ++index;
            }
        }

        // Reconcile desired work with pending/running jobs.
        for (auto& [id, state] : books) {
            auto desiredIt = desired.find(id);
            const std::map<int64_t, JobPriority>* wanted =
                desiredIt != desired.end() ? &desiredIt->second : nullptr;

            for (auto it = state->inflight.begin(); it != state->inflight.end();) {
                const int64_t chunk = it->first;
                bool keep = false;
                if (wanted != nullptr) {
                    const auto wantIt = wanted->find(chunk);
                    keep = wantIt != wanted->end() && wantIt->second == it->second.priority;
                }
                if (keep) {
                    ++it;
                    continue;
                }
                if (it->second.jobId != 0) {
                    scheduler.cancel(it->second.jobId);
                }
                it = state->inflight.erase(it);
            }

            if (wanted == nullptr) {
                continue;
            }
            for (const auto& [chunk, priority] : *wanted) {
                if (state->inflight.find(chunk) == state->inflight.end()) {
                    submitJobLocked(state, chunk, priority);
                }
            }
        }

        collectProgressEventsLocked(events);
    }

    void publish(const std::vector<OrchestratorEvent>& events) {
        if (events.empty()) {
            return;
        }
        std::vector<Listener> callbacks;
        {
            std::lock_guard<std::mutex> lock(mutex);
            callbacks.reserve(listeners.size());
            for (const auto& [id, listener] : listeners) {
                (void)id;
                callbacks.push_back(listener);
            }
        }
        if (callbacks.empty()) {
            return;
        }
        for (const auto& event : events) {
            for (const auto& listener : callbacks) {
                try {
                    listener(event);
                } catch (const std::exception& e) {
                    Logging::Get()->warn("SyncOrchestrator listener threw: {}", e.what());
                } catch (...) { // NOLINT(bugprone-empty-catch)
                }
            }
        }
    }

    void finishJob(const std::shared_ptr<BookState>& state, int64_t chunk, std::uint64_t token) {
        std::vector<OrchestratorEvent> events;
        {
            std::lock_guard<std::mutex> lock(mutex);
            auto it = state->inflight.find(chunk);
            if (it != state->inflight.end() && it->second.token == token) {
                state->inflight.erase(it);
            }
            if (!state->detached && !shuttingDown) {
                replanLocked(events);
            }
        }
        publish(events);
    }

    void cancelAllTaggedLocked() {
        scheduler.cancelMatching([this](const JobInfo& info) {
            return info.kind == "sync" && info.dedupeKey.rfind(tag, 0) == 0;
        });
    }

    void cancelBookLocked(const BookId& book) {
        scheduler.cancelMatching([this, &book](const JobInfo& info) {
            return info.bookId == book && info.kind == "sync" && info.dedupeKey.rfind(tag, 0) == 0;
        });
    }

    void refreshBookLocked(BookState& state) {
        if (state.session == nullptr) {
            return;
        }
        checkInvalidationLocked(state);
        state.sentenceIndex = SentenceIndex::build(state.session->store());
    }

    void onSessionEvent(const BookId& book, BookEventType type) {
        if (type != BookEventType::TextImported) {
            return;
        }
        std::vector<OrchestratorEvent> events;
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (shuttingDown) {
                return;
            }
            auto it = books.find(book);
            if (it == books.end() || it->second->detached) {
                return;
            }
            refreshBookLocked(*it->second);
            replanLocked(events);
        }
        publish(events);
    }
};

SyncOrchestrator::SyncOrchestrator(JobScheduler& scheduler, OrchestratorConfig config,
                                   TranscriberFactory transcriberFactory)
    : impl_(std::make_shared<Impl>(scheduler, std::move(config), std::move(transcriberFactory))) {}

SyncOrchestrator::~SyncOrchestrator() {
    if (impl_) {
        shutdown();
    }
}

void SyncOrchestrator::attachBook(const BookId& book, BookSession& session) {
    std::vector<OrchestratorEvent> events;
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        auto existing = impl_->books.find(book);
        if (existing != impl_->books.end()) {
            auto oldState = existing->second;
            oldState->detached = true;
            if (oldState->sessionListenerId != 0 && oldState->session != nullptr) {
                oldState->session->unsubscribe(oldState->sessionListenerId);
                oldState->sessionListenerId = 0;
            }
            impl_->cancelBookLocked(book);
            impl_->books.erase(existing);
        }
        auto state = std::make_shared<Impl::BookState>();
        state->id = book;
        state->session = &session;
        state->pipeline = std::make_shared<SyncPipeline>(impl_->scheduler, session,
                                                         impl_->config.sync, *impl_->pool);
        impl_->books.emplace(book, state);
        if (impl_->focus.has_value() && impl_->focus.value().book == book) {
            impl_->scheduler.setActiveBook(book);
        }
        std::weak_ptr<Impl> weak = impl_;
        state->sessionListenerId = session.subscribe([weak, book](const BookEvent& event) {
            if (auto self = weak.lock()) {
                self->onSessionEvent(book, event.type);
            }
        });
        impl_->refreshBookLocked(*state);
        if (!impl_->shuttingDown) {
            impl_->replanLocked(events);
        }
    }
    impl_->publish(events);
}

void SyncOrchestrator::detachBook(const BookId& book) {
    std::unique_lock<std::mutex> lock(impl_->mutex);
    auto it = impl_->books.find(book);
    if (it == impl_->books.end()) {
        return;
    }
    auto state = it->second;
    state->detached = true;
    impl_->cancelBookLocked(book);
    impl_->books.erase(it);
    const int listenerId = state->sessionListenerId;
    state->sessionListenerId = 0;
    impl_->activeDone.wait(lock, [&] { return state->active == 0; });
    state->inflight.clear();
    lock.unlock();
    if (listenerId != 0 && state->session != nullptr) {
        state->session->unsubscribe(listenerId);
    }
}

void SyncOrchestrator::refreshBook(const BookId& book) {
    std::vector<OrchestratorEvent> events;
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        auto it = impl_->books.find(book);
        if (it == impl_->books.end()) {
            return;
        }
        it->second->paused = false;
        impl_->refreshBookLocked(*it->second);
        if (!impl_->shuttingDown) {
            impl_->replanLocked(events);
        }
    }
    impl_->publish(events);
}

void SyncOrchestrator::setBackgroundProcessing(bool enabled) {
    std::vector<OrchestratorEvent> events;
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->backgroundEnabled = enabled;
        if (!impl_->shuttingDown) {
            impl_->replanLocked(events);
        }
    }
    impl_->publish(events);
}

void SyncOrchestrator::setPlatformPowerState(const PlatformPowerState& state) {
    std::vector<OrchestratorEvent> events;
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->powerState = state;
        if (!impl_->shuttingDown) {
            impl_->replanLocked(events);
        }
    }
    impl_->publish(events);
}

PlatformPowerState SyncOrchestrator::platformPowerState() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->powerState;
}

bool SyncOrchestrator::backgroundProcessingActive() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->backgroundActiveLocked();
}

void SyncOrchestrator::setFocus(const Focus& focus) {
    std::vector<OrchestratorEvent> events;
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        Focus normalized = focus;
        if (normalized.mode == ReadingMode::Text && normalized.textPosition.globalTokenIndex < 0 &&
            normalized.textPosition.charOffset > 0) {
            if (auto it = impl_->books.find(normalized.book);
                it != impl_->books.end() && it->second->session != nullptr) {
                if (const auto token = it->second->session->tokenAtDisplayOffset(
                        normalized.textPosition.charOffset)) {
                    normalized.textPosition.nodeId = token->nodeId;
                    normalized.textPosition.tokenIndex = token->tokenIndex;
                    normalized.textPosition.globalTokenIndex = token->globalIndex;
                    normalized.textPosition.charOffset = token->displayStart;
                }
            }
        }
        if (!normalized.book.empty()) {
            if (auto it = impl_->books.find(normalized.book); it != impl_->books.end()) {
                it->second->paused = false;
                impl_->scheduler.setActiveBook(normalized.book);
            }
        }
        impl_->focus = normalized;
        if (!impl_->shuttingDown) {
            impl_->replanLocked(events);
        }
    }
    impl_->publish(events);
}

void SyncOrchestrator::clearFocus() {
    std::vector<OrchestratorEvent> events;
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->focus.reset();
        impl_->scheduler.setActiveBook({});
        if (!impl_->shuttingDown) {
            impl_->replanLocked(events);
        }
    }
    impl_->publish(events);
}

void SyncOrchestrator::requestSyncAt(const BookId& book, const TextPosition& position) {
    Focus focus;
    focus.book = book;
    focus.mode = ReadingMode::Text;
    focus.textPosition = position;
    setFocus(focus);
}

void SyncOrchestrator::requestSyncAroundAudio(const BookId& book, double audioSeconds) {
    Focus focus;
    focus.book = book;
    focus.mode = ReadingMode::Audio;
    focus.audioSeconds = audioSeconds;
    setFocus(focus);
}

std::size_t SyncOrchestrator::cancelBook(const BookId& book) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    auto it = impl_->books.find(book);
    if (it == impl_->books.end()) {
        return 0;
    }
    auto& state = *it->second;
    state.paused = true;
    const std::size_t cancelled = state.inflight.size();
    impl_->cancelBookLocked(book);
    state.inflight.clear();
    return cancelled;
}

SyncProgress SyncOrchestrator::progress(const BookId& book) const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    auto it = impl_->books.find(book);
    if (it == impl_->books.end()) {
        return SyncProgress{};
    }
    return impl_->computeProgressLocked(*it->second);
}

bool SyncOrchestrator::isCovered(const BookId& book, double startSeconds, double endSeconds) const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    auto it = impl_->books.find(book);
    if (it == impl_->books.end() || it->second->session == nullptr) {
        return false;
    }
    return it->second->session->sync().coverage().isCovered(startSeconds, endSeconds,
                                                            impl_->config.sync.algorithmVersion);
}

std::vector<BookId> SyncOrchestrator::unfinishedBooks() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    std::vector<BookId> result;
    for (const auto& [id, state] : impl_->books) {
        const SyncProgress p = impl_->computeProgressLocked(*state);
        if (p.state != SyncState::Complete && p.state != SyncState::Unavailable) {
            result.push_back(id);
        }
    }
    return result;
}

int SyncOrchestrator::subscribe(Listener listener) {
    if (!listener) {
        return 0;
    }
    std::lock_guard<std::mutex> lock(impl_->mutex);
    const int id = impl_->nextListenerId++;
    impl_->listeners.emplace(id, std::move(listener));
    return id;
}

void SyncOrchestrator::unsubscribe(int listenerId) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->listeners.erase(listenerId);
}

void SyncOrchestrator::shutdown() {
    if (!impl_) {
        return;
    }
    std::unique_lock<std::mutex> lock(impl_->mutex);
    if (impl_->shuttingDown) {
        impl_->activeDone.wait(lock, [&] { return impl_->activeJobs == 0; });
        return;
    }
    impl_->shuttingDown = true;
    impl_->cancelAllTaggedLocked();
    impl_->activeDone.wait(lock, [&] { return impl_->activeJobs == 0; });
}
