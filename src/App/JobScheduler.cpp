#include "reader/App/JobScheduler.hpp"

#include "reader/Logging/logging.hpp"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

/// Shared cancellation state between scheduler and a running job.
struct JobState {
    std::atomic<bool> cancelled{false};
};

JobContext::JobContext(const std::shared_ptr<JobState>& state) : state_(state) {}

bool JobContext::cancelled() const noexcept {
    return state_ != nullptr && state_->cancelled.load(std::memory_order_acquire);
}

void JobContext::checkpoint() const {
    if (cancelled()) {
        throw JobCancelled();
    }
}

namespace {

struct Job {
    JobId id = 0;
    JobInfo info;
    std::function<void(JobContext&)> task;
    std::shared_ptr<JobState> state;
    std::uint64_t sequence = 0;
};

std::string dedupeComposite(const std::string& bookId, const std::string& kind,
                            const std::string& dedupeKey) {
    return bookId + '\x1f' + kind + '\x1f' + dedupeKey;
}

} // namespace

struct JobScheduler::Impl {
    std::size_t workerCount = 1;
    std::size_t reservedForeground = 0;

    mutable std::mutex mutex;
    std::condition_variable wake;
    std::condition_variable idle;

    std::vector<Job> pending;
    struct RunningJob {
        JobInfo info;
        std::shared_ptr<JobState> state;
    };
    std::vector<RunningJob> running;

    std::vector<std::thread> workers;
    JobId nextId = 1;
    std::uint64_t nextSequence = 0;
    bool stopping = false;
    bool shutdownDone = false;
    std::string activeBook;

    ~Impl() = default;

    static int effectivePriority(JobPriority priority) { return static_cast<int>(priority); }

    static bool isForeground(JobPriority priority) {
        return static_cast<int>(priority) <= static_cast<int>(JobPriority::P2CurrentRest);
    }

    // Requires mutex locked. Returns index into pending or -1.
    int pickNext() const {
        if (pending.empty()) {
            return -1;
        }

        int best = -1;
        int bestPriority = 1000;
        bool hasForeground = false;
        for (const auto& job : pending) {
            if (isForeground(job.info.priority)) {
                hasForeground = true;
                break;
            }
        }

        const std::size_t runningCount = running.size();
        for (std::size_t i = 0; i < pending.size(); ++i) {
            const auto& job = pending[i];
            const int priority = effectivePriority(job.info.priority);
            if (!hasForeground && !isForeground(job.info.priority)) {
                // Spare-capacity work only runs while reserved foreground slots
                // remain free (i.e. the workers that could run it are not busy).
                if (runningCount + 1 > workerCount - reservedForeground) {
                    continue;
                }
            }
            if (priority < bestPriority ||
                (priority == bestPriority && (best < 0 || job.sequence < pending[best].sequence))) {
                best = static_cast<int>(i);
                bestPriority = priority;
            }
        }
        return best;
    }

    void workerLoop() {
        auto logger = Logging::Get();
        for (;;) {
            Job job;
            {
                std::unique_lock<std::mutex> lock(mutex);
                wake.wait(lock, [this] {
                    if (stopping) {
                        return true;
                    }
                    if (pending.empty() || running.size() >= workerCount) {
                        return false;
                    }
                    return pickNext() >= 0;
                });
                if (stopping) {
                    return;
                }
                const int index = pickNext();
                if (index < 0) {
                    continue;
                }
                job = std::move(pending[static_cast<std::size_t>(index)]);
                pending.erase(pending.begin() + index);
                running.push_back(RunningJob{job.info, job.state});
            }

            JobContext context(job.state);
            try {
                if (job.task) {
                    job.task(context);
                }
            } catch (const JobCancelled&) {
                logger->debug("Job cancelled: id={}, kind='{}', book='{}'", job.id, job.info.kind,
                              job.info.bookId);
            } catch (const std::exception& e) {
                logger->error("Job failed: id={}, kind='{}', book='{}', error='{}'", job.id,
                              job.info.kind, job.info.bookId, e.what());
            } catch (...) {
                logger->error("Job failed with unknown error: id={}, kind='{}', book='{}'", job.id,
                              job.info.kind, job.info.bookId);
            }

            {
                std::lock_guard<std::mutex> lock(mutex);
                const auto it =
                    std::find_if(running.begin(), running.end(),
                                 [&](const RunningJob& entry) { return entry.info.id == job.id; });
                if (it != running.end()) {
                    running.erase(it);
                }
                wake.notify_all();
                if (pending.empty() && running.empty()) {
                    idle.notify_all();
                }
            }
        }
    }
};

JobScheduler::JobScheduler(std::size_t workerCount, std::size_t reservedForeground)
    : impl_(std::make_unique<Impl>()) {
    if (workerCount == 0) {
        const unsigned hardware = std::thread::hardware_concurrency();
        workerCount = hardware > 1 ? static_cast<std::size_t>(hardware) - 1 : 1;
    }
    impl_->workerCount = std::max<std::size_t>(1, workerCount);
    if (reservedForeground == 0) {
        impl_->reservedForeground = impl_->workerCount > 1 ? 1 : 0;
    } else {
        impl_->reservedForeground = std::min(reservedForeground, impl_->workerCount - 1);
    }

    impl_->workers.reserve(impl_->workerCount);
    for (std::size_t i = 0; i < impl_->workerCount; ++i) {
        impl_->workers.emplace_back([this] { impl_->workerLoop(); });
    }
}

JobScheduler::~JobScheduler() { shutdown(); }

JobId JobScheduler::submit(JobSpec spec) {
    if (!spec.task) {
        return 0;
    }
    auto logger = Logging::Get();

    Job job;
    job.info.bookId = std::move(spec.bookId);
    job.info.kind = std::move(spec.kind);
    job.info.dedupeKey = std::move(spec.dedupeKey);
    job.info.priority = spec.priority;
    job.task = std::move(spec.task);
    job.state = std::make_shared<JobState>();

    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (impl_->stopping) {
        return 0;
    }

    const std::string composite =
        job.info.dedupeKey.empty()
            ? std::string()
            : dedupeComposite(job.info.bookId, job.info.kind, job.info.dedupeKey);

    if (!composite.empty()) {
        // Check pending duplicates.
        for (auto it = impl_->pending.begin(); it != impl_->pending.end(); ++it) {
            if (dedupeComposite(it->info.bookId, it->info.kind, it->info.dedupeKey) != composite) {
                continue;
            }
            if (static_cast<int>(it->info.priority) <= static_cast<int>(job.info.priority)) {
                // Existing job is at least as important: keep it.
                return it->id;
            }
            // New job is more important: drop the stale pending job.
            it->state->cancelled.store(true, std::memory_order_release);
            impl_->pending.erase(it);
            break;
        }

        // Cancel a running duplicate if the new job is at least as important.
        for (auto& entry : impl_->running) {
            if (dedupeComposite(entry.info.bookId, entry.info.kind, entry.info.dedupeKey) !=
                composite) {
                continue;
            }
            if (static_cast<int>(job.info.priority) <= static_cast<int>(entry.info.priority)) {
                entry.state->cancelled.store(true, std::memory_order_release);
            } else {
                // A more important duplicate is already running.
                return entry.info.id;
            }
        }
    }

    job.id = impl_->nextId++;
    job.sequence = impl_->nextSequence++;
    job.info.id = job.id;
    impl_->pending.push_back(std::move(job));
    impl_->wake.notify_all();
    logger->debug("Job submitted: id={}, kind='{}', book='{}', priority={}", impl_->nextId - 1,
                  impl_->pending.back().info.kind, impl_->pending.back().info.bookId,
                  static_cast<int>(impl_->pending.back().info.priority));
    return impl_->nextId - 1;
}

bool JobScheduler::cancel(JobId id) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    bool affected = false;
    auto it = std::find_if(impl_->pending.begin(), impl_->pending.end(),
                           [&](const Job& job) { return job.id == id; });
    if (it != impl_->pending.end()) {
        it->state->cancelled.store(true, std::memory_order_release);
        impl_->pending.erase(it);
        affected = true;
        impl_->idle.notify_all();
    }
    for (auto& entry : impl_->running) {
        if (entry.info.id == id) {
            entry.state->cancelled.store(true, std::memory_order_release);
            affected = true;
        }
    }
    return affected;
}

std::size_t JobScheduler::cancelMatching(const std::function<bool(const JobInfo&)>& predicate) {
    if (!predicate) {
        return 0;
    }
    std::lock_guard<std::mutex> lock(impl_->mutex);
    std::size_t affected = 0;

    const auto pendingEnd =
        std::remove_if(impl_->pending.begin(), impl_->pending.end(), [&](const Job& job) {
            if (!predicate(job.info)) {
                return false;
            }
            job.state->cancelled.store(true, std::memory_order_release);
            ++affected;
            return true;
        });
    impl_->pending.erase(pendingEnd, impl_->pending.end());

    for (auto& entry : impl_->running) {
        if (predicate(entry.info)) {
            entry.state->cancelled.store(true, std::memory_order_release);
            ++affected;
        }
    }
    if (affected > 0) {
        impl_->idle.notify_all();
    }
    return affected;
}

void JobScheduler::setActiveBook(std::string bookId) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->activeBook = std::move(bookId);
}

std::string JobScheduler::activeBook() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->activeBook;
}

void JobScheduler::waitIdle() {
    std::unique_lock<std::mutex> lock(impl_->mutex);
    impl_->idle.wait(lock, [this] {
        return impl_->stopping || (impl_->pending.empty() && impl_->running.empty());
    });
}

void JobScheduler::shutdown() {
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        if (impl_->shutdownDone) {
            return;
        }
        impl_->stopping = true;
        for (auto& job : impl_->pending) {
            job.state->cancelled.store(true, std::memory_order_release);
        }
        for (auto& entry : impl_->running) {
            entry.state->cancelled.store(true, std::memory_order_release);
        }
        impl_->pending.clear();
        impl_->wake.notify_all();
    }
    for (auto& worker : impl_->workers) {
        if (worker.joinable()) {
            worker.join();
        }
    }
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->workers.clear();
        impl_->shutdownDone = true;
        impl_->idle.notify_all();
    }
}

bool JobScheduler::isShutdown() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->stopping;
}

std::size_t JobScheduler::workerCount() const { return impl_->workerCount; }

std::size_t JobScheduler::pendingCount() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->pending.size();
}

std::size_t JobScheduler::runningCount() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->running.size();
}
