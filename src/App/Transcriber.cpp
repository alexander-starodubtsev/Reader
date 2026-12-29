#include "reader/App/Transcriber.hpp"

#include "reader/Audio/AudioTranscriber.hpp"
#include "reader/Logging/logging.hpp"

#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {

class WhisperTranscriber final : public Transcriber {
  public:
    explicit WhisperTranscriber(const std::string& modelPath) : transcriber_(modelPath) {}

    void setLanguage(const std::string& language) override {
        if (language == requested_) {
            return;
        }
        requested_ = language;
        // Empty clears manual override and lets the wrapped transcriber
        // auto-detect on next call. Non-empty overrides until changed.
        transcriber_.changeLanguage(language);
    }

    TranscriptResult transcribe(const std::vector<float>& samples,
                                double chunkStartSeconds) override {
        return transcriber_.transcribeSamplesDetailed(samples, chunkStartSeconds);
    }

  private:
    AudioTranscriber transcriber_;
    std::string requested_;
};

} // namespace

std::unique_ptr<Transcriber> makeWhisperTranscriber(const std::string& modelPath) {
    return std::make_unique<WhisperTranscriber>(modelPath);
}

struct TranscriberPool::Impl {
    Factory factory;
    std::size_t maxContexts = 1;
    mutable std::mutex mutex;
    std::condition_variable available;
    std::vector<std::unique_ptr<Transcriber>> idle;
    std::size_t created = 0;
};

TranscriberPool::Lease::Lease(std::shared_ptr<Impl> pool, std::unique_ptr<Transcriber> transcriber)
    : pool_(std::move(pool)), transcriber_(std::move(transcriber)) {}

TranscriberPool::Lease::~Lease() { reset(); }

TranscriberPool::Lease::Lease(Lease&& other) noexcept
    : pool_(std::move(other.pool_)), transcriber_(std::move(other.transcriber_)) {}

TranscriberPool::Lease& TranscriberPool::Lease::operator=(Lease&& other) noexcept {
    if (this != &other) {
        reset();
        pool_ = std::move(other.pool_);
        transcriber_ = std::move(other.transcriber_);
    }
    return *this;
}

void TranscriberPool::Lease::reset() noexcept {
    if (!transcriber_) {
        pool_.reset();
        return;
    }
    try {
        std::lock_guard<std::mutex> lock(pool_->mutex);
        pool_->idle.push_back(std::move(transcriber_));
        pool_->available.notify_one();
    } catch (...) { // NOLINT(bugprone-empty-catch)
        // Destruction must not throw; dropping the context is safe.
    }
    transcriber_.reset();
    pool_.reset();
}

TranscriberPool::TranscriberPool(Factory factory, std::size_t maxContexts)
    : impl_(std::make_shared<Impl>()) {
    if (!factory) {
        throw std::invalid_argument("TranscriberPool: null factory");
    }
    impl_->factory = std::move(factory);
    impl_->maxContexts = std::max<std::size_t>(1, maxContexts);
}

TranscriberPool::~TranscriberPool() = default;

TranscriberPool::Lease TranscriberPool::acquire() {
    std::unique_lock<std::mutex> lock(impl_->mutex);
    impl_->available.wait(
        lock, [this] { return !impl_->idle.empty() || impl_->created < impl_->maxContexts; });

    if (!impl_->idle.empty()) {
        auto transcriber = std::move(impl_->idle.back());
        impl_->idle.pop_back();
        return Lease(impl_, std::move(transcriber));
    }

    ++impl_->created;
    lock.unlock();
    std::unique_ptr<Transcriber> transcriber;
    try {
        transcriber = impl_->factory();
        if (!transcriber) {
            throw std::runtime_error("TranscriberPool: factory returned null");
        }
    } catch (...) {
        lock.lock();
        --impl_->created;
        impl_->available.notify_one();
        throw;
    }
    return Lease(impl_, std::move(transcriber));
}

std::size_t TranscriberPool::maxContexts() const { return impl_->maxContexts; }

std::size_t TranscriberPool::created() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->created;
}
