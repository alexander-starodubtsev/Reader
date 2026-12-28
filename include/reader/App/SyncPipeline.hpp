#pragma once

/**
 * @file
 * @brief Per-book chunked synchronization pipeline over JobScheduler.
 * @addtogroup group_app_services
 * @{
 */

#include "reader/App/BookSession.hpp"
#include "reader/App/JobScheduler.hpp"
#include "reader/App/Transcriber.hpp"
#include "reader/Sync/Aligner.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>

/**
 * @brief On-demand synchronization pipeline for one book.
 *
 * JobScheduler tasks produced here walk audio chunks, decode only the needed
 * ranges, reuse cached transcripts keyed by content/model/language/options,
 * call SyncService::alignTranscript() and persist anchors/coverage. Work for
 * already processed or cached chunks is skipped, so requesting overlapping
 * ranges is cheap and restart-safe.
 *
 * The scheduler uses a per-book id (the normalized book directory). Job kind
 * is "sync"; dedupe keys identify the chunk range, so re-requesting a range at
 * a higher priority cancels/replaces stale lower-priority work.
 *
 * Thread-safety: request/cancel methods may be called from any thread. The
 * pipeline must be destroyed before the scheduler it was built on (or the
 * scheduler shutdown first).
 */
class SyncPipeline {
  public:
    struct Config {
        /// Whisper model file path (used by the default Whisper factory).
        std::string modelPath;
        /// Version tag stored on anchors and transcript cache keys.
        /// Defaults to the model filename stem when empty.
        std::string modelVersion;
        /// Recognition language; empty enables Whisper auto-detection.
        std::string language;
        /// Hash/tag of decoding options that affect transcripts.
        std::string optionsHash = "v1";
        /// Audio chunk size in seconds (Whisper window is 30 s max).
        double chunkSeconds = 30.0;
        /// Algorithm version stored on anchors/coverage; bump to invalidate.
        int algorithmVersion = 1;
        /// Local alignment settings (nominal cadence, window, thresholds).
        AlignmentConfig alignment;
        /// Maximum simultaneous Whisper contexts created by this pipeline.
        std::size_t maxTranscribers = 1;
    };

    using TranscriberFactory = TranscriberPool::Factory;

    SyncPipeline(JobScheduler& scheduler, BookSession& session, Config config,
                 TranscriberFactory transcriberFactory);

    /**
     * @brief Uses an externally owned/shared transcriber pool.
     *
     * The pool must outlive this pipeline. Config::maxTranscribers is ignored
     * because concurrency is bounded by the shared pool.
     */
    SyncPipeline(JobScheduler& scheduler, BookSession& session, Config config,
                 TranscriberPool& sharedPool);
    ~SyncPipeline();

    SyncPipeline(const SyncPipeline&) = delete;
    SyncPipeline& operator=(const SyncPipeline&) = delete;

    /// Identifier used for scheduler bookId/active-book policies.
    const std::string& bookId() const;

    const Config& config() const;

    /// Total audiobook duration in seconds (0 if audio is unavailable).
    double audioDuration() const;
    /// Index of the last chunk covering the audiobook, or -1 if unavailable.
    std::int64_t lastChunkIndex() const;
    /// [start, end) seconds bounds of a chunk, clamped to the audiobook duration.
    std::pair<double, double> chunkBounds(std::int64_t chunkIndex) const;
    /// Stable cache hash identifying a chunk's source audio range.
    std::string chunkContentHash(std::int64_t chunkIndex) const;

    /// Fingerprint of the current audio files/sizes/mtimes (for cache invalidation).
    std::string audioFingerprint() const;

    /**
     * @brief Executes sync for [startSeconds, endSeconds) under a caller-owned job context.
     *
     * Useful for orchestration layers that manage scheduling/dedupe/priority
     * themselves. Chunk failures are recorded as coverage and do not abort the
     * remaining range; cancellation propagates via JobCancelled.
     */
    void processRange(JobContext& context, double startSeconds, double endSeconds);

    /**
     * @brief Schedules processing for audio in [startSeconds, endSeconds).
     *
     * The range is snapped to whole chunk indices. Returns 0 when the range is
     * empty, outside the audiobook, or the scheduler rejected the job.
     */
    JobId requestRange(double startSeconds, double endSeconds,
                       JobPriority priority = JobPriority::P2CurrentRest);

    /**
     * @brief Schedules chunks around a playhead position.
     *
     * Covers chunk `center` and `chunksBehind`/`chunksAhead` neighboring chunks,
     * clamped to the audiobook. Useful for P0/P1 prefetch requests.
     */
    JobId requestAround(double centerSeconds, int chunksBehind, int chunksAhead,
                        JobPriority priority = JobPriority::P1CurrentNear);

    /// Cancels pending and running jobs created by this pipeline.
    std::size_t cancelAll();

  private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

/** @} */ // group_app_services
