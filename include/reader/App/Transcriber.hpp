#pragma once

/**
 * @file
 * @brief Abstract speech-to-text interface and bounded transcriber pool.
 * @addtogroup group_app_services
 * @{
 */

#include "reader/Sync/Transcript.hpp"

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <vector>

/**
 * @brief Abstract speech-to-text engine used by the sync pipeline.
 *
 * Implementations are not thread-safe and are owned by one job at a time via
 * TranscriberPool::Lease. The real implementation wraps whisper.cpp; tests and
 * alternative engines can implement this interface directly.
 */
class Transcriber {
  public:
    virtual ~Transcriber() = default;

    /// Selects the recognition language (empty = auto-detect).
    virtual void setLanguage(const std::string& language) = 0;

    /**
     * @brief Transcribes 16 kHz mono float samples positioned at absolute book time.
     *
     * @param samples PCM samples in [-1, 1].
     * @param chunkStartSeconds Absolute start time of the chunk in the audiobook.
     */
    virtual TranscriptResult transcribe(const std::vector<float>& samples,
                                        double chunkStartSeconds) = 0;
};

/// Creates a Whisper-backed transcriber (loads the model when constructed).
std::unique_ptr<Transcriber> makeWhisperTranscriber(const std::string& modelPath);

/**
 * @brief Bounded, thread-safe pool of transcribers (bounded Whisper contexts).
 *
 * Loading a Whisper model is expensive, so contexts are created lazily up to
 * maxContexts and reused across jobs. acquire() blocks when all contexts are
 * busy; the returned Lease returns the context to the pool on destruction.
 */
class TranscriberPool {
  public:
    struct Impl;
    using Factory = std::function<std::unique_ptr<Transcriber>()>;

    class Lease {
      public:
        Lease() = default;
        ~Lease();
        Lease(Lease&& other) noexcept;
        Lease& operator=(Lease&& other) noexcept;
        Lease(const Lease&) = delete;
        Lease& operator=(const Lease&) = delete;

        explicit operator bool() const noexcept { return transcriber_ != nullptr; }
        Transcriber& operator*() const { return *transcriber_; }
        Transcriber* operator->() const noexcept { return transcriber_.get(); }
        Transcriber* get() const noexcept { return transcriber_.get(); }

        /// Returns the context to the pool immediately (idempotent).
        void reset() noexcept;

      private:
        friend class TranscriberPool;
        Lease(std::shared_ptr<Impl> pool, std::unique_ptr<Transcriber> transcriber);

        std::shared_ptr<Impl> pool_;
        std::unique_ptr<Transcriber> transcriber_;
    };

    /**
     * @param factory Creates a new transcriber (called outside the pool lock).
     * @param maxContexts Maximum concurrent contexts (0 is clamped to 1).
     */
    TranscriberPool(Factory factory, std::size_t maxContexts);
    ~TranscriberPool();

    TranscriberPool(const TranscriberPool&) = delete;
    TranscriberPool& operator=(const TranscriberPool&) = delete;

    /// Waits for a free context, creating one if the pool is below its limit.
    Lease acquire();

    std::size_t maxContexts() const;
    /// Number of contexts created so far (idle + in use).
    std::size_t created() const;

  private:
    std::shared_ptr<Impl> impl_;
};

/** @} */ // group_app_services
