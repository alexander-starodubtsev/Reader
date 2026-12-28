#pragma once

/**
 * @file
 * @brief Prioritized worker pool with dedupe, cancellation and reserved foreground capacity.
 * @addtogroup group_app_services
 * @{
 */

#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <string>

/// Scheduling priority, lower value means more important.
enum class JobPriority : std::uint8_t {
    /// User-visible immediate work (current playhead, requested destination).
    P0UserImmediate = 0,
    /// Current book near the playhead (prefetch / nearby validation).
    P1CurrentNear = 1,
    /// Remainder of the current book.
    P2CurrentRest = 2,
    /// Other opened books, only using spare capacity.
    P3OtherBooks = 3,
    /// Maintenance (cleanup, compaction, reindexing).
    P4Maintenance = 4,
};

/// Thrown by JobContext::checkpoint() when the job was cancelled or shut down.
class JobCancelled : public std::exception {
  public:
    const char* what() const noexcept override { return "job cancelled"; }
};

/**
 * @brief Access to cancellation/checkpoint state of a running job.
 *
 * Passed to the job task. Tasks must call checkpoint() at safe boundaries
 * (between audio chunks, batches, segments) and unwind when it throws, so
 * partially written state can be rolled back or committed consistently.
 */
class JobContext {
  public:
    JobContext(const JobContext&) = delete;
    JobContext& operator=(const JobContext&) = delete;

    /// True once cancellation was requested or the scheduler is shutting down.
    bool cancelled() const noexcept;

    /// Throws JobCancelled if the job was cancelled.
    void checkpoint() const;

  private:
    friend class JobScheduler;
    explicit JobContext(const std::shared_ptr<struct JobState>& state);

    std::shared_ptr<struct JobState> state_;
};

/// Unique identifier of a submitted job (0 is invalid).
using JobId = std::uint64_t;

/// Description of the work submitted to JobScheduler.
struct JobSpec {
    /// Book this job belongs to (empty for global maintenance).
    std::string bookId;
    /// Job kind, e.g. "sync", "import", "index".
    std::string kind;
    /// Optional dedupe key within (bookId, kind). A newer job with the same key
    /// replaces a pending job with equal or lower priority and cancels a running
    /// one when the new job is at least as important.
    std::string dedupeKey;
    /// Scheduling priority.
    JobPriority priority = JobPriority::P2CurrentRest;
    /// Task executed on a worker thread. Must be exception-safe and cooperative.
    std::function<void(JobContext&)> task;
};

/// Read-only job information exposed for inspection/cancellation predicates.
struct JobInfo {
    JobId id = 0;
    std::string bookId;
    std::string kind;
    std::string dedupeKey;
    JobPriority priority = JobPriority::P2CurrentRest;
};

/**
 * @brief Bounded worker pool with priority queues, cooperative cancellation and dedupe.
 *
 * Jobs are ordered by priority and FIFO within a priority. To keep the UI
 * responsive, the lowest-priority work is throttled: P3/P4 jobs only run while
 * at least `reservedForeground` workers are free, so foreground work never
 * waits for an idle worker.
 *
 * The queue lives in memory. Persistent progress is the responsibility of the
 * task (coverage/anchors/transcripts checked in `reader_core` databases); after
 * a restart callers rebuild pending work from persisted coverage state.
 */
class JobScheduler {
  public:
    /**
     * @param workerCount Number of worker threads (0 = hardware_concurrency - 1, min 1).
     * @param reservedForeground Workers kept free for P0-P2 when workers > 1
     *        (0 = automatic: 1 when workerCount > 1, otherwise 0).
     */
    explicit JobScheduler(std::size_t workerCount = 0, std::size_t reservedForeground = 0);
    ~JobScheduler();

    JobScheduler(const JobScheduler&) = delete;
    JobScheduler& operator=(const JobScheduler&) = delete;

    /**
     * @brief Enqueues a job.
     *
     * Returns the id of the new job, or the id of an existing at-least-as-important
     * job that was kept because of dedupe. Returns 0 if the scheduler is stopped
     * or the spec has no task.
     */
    JobId submit(JobSpec spec);

    /// Cancels a pending or running job. Returns true if a job was affected.
    bool cancel(JobId id);

    /// Cancels all pending and running jobs matching the predicate.
    std::size_t cancelMatching(const std::function<bool(const JobInfo&)>& predicate);

    /// Sets the book currently in the foreground (informational for policies).
    void setActiveBook(std::string bookId);
    std::string activeBook() const;

    /// Blocks until no jobs are pending or running (or the scheduler is stopped).
    void waitIdle();

    /// Cancels all jobs and joins the workers. Idempotent.
    void shutdown();

    bool isShutdown() const;
    std::size_t workerCount() const;
    std::size_t pendingCount() const;
    std::size_t runningCount() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/** @} */ // group_app_services
