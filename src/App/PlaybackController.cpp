#include "reader/App/PlaybackController.hpp"

#include "reader/Audio/Decoder.hpp"
#include "reader/Logging/logging.hpp"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

namespace {

constexpr int kPlaybackSampleRate = 48000;
constexpr int kPlaybackChannels = 2;
constexpr double kTargetBufferSeconds = 1.5;
constexpr double kFeedSeconds = 0.25;
constexpr double kEndEpsilonSeconds = 0.02;
constexpr auto kTick = std::chrono::milliseconds(15);

AudioTarget playbackTarget() { return AudioTarget::playback(); }

} // namespace

// ===========================================================================
// NullAudioOutput
// ===========================================================================

void NullAudioOutput::open(const AudioTarget& format) {
    std::lock_guard<std::mutex> lock(mutex_);
    format_ = format;
    opened_ = true;
    running_ = false;
    queuedFrames_ = 0;
    playedFrames_ = 0.0;
    lastUpdate_ = std::chrono::steady_clock::now();
}

void NullAudioOutput::close() {
    std::lock_guard<std::mutex> lock(mutex_);
    opened_ = false;
    running_ = false;
    queuedFrames_ = 0;
}

void NullAudioOutput::advanceLocked() const {
    const auto now = std::chrono::steady_clock::now();
    if (running_ && opened_) {
        const double elapsed = std::chrono::duration<double>(now - lastUpdate_).count();
        const double rate =
            format_.sampleRate > 0 ? static_cast<double>(format_.sampleRate) : 48000.0;
        const double wantedFrames = elapsed * rate;
        const double consumed = std::min(static_cast<double>(queuedFrames_), wantedFrames);
        playedFrames_ += consumed;
        queuedFrames_ -= static_cast<std::size_t>(std::llround(consumed));
    }
    lastUpdate_ = now;
}

void NullAudioOutput::start() {
    std::lock_guard<std::mutex> lock(mutex_);
    advanceLocked();
    running_ = true;
}

void NullAudioOutput::pause() {
    std::lock_guard<std::mutex> lock(mutex_);
    advanceLocked();
    running_ = false;
}

void NullAudioOutput::flush() {
    std::lock_guard<std::mutex> lock(mutex_);
    queuedFrames_ = 0;
    playedFrames_ = 0.0;
    lastUpdate_ = std::chrono::steady_clock::now();
}

void NullAudioOutput::write(const float* samples, std::size_t frames) {
    (void)samples;
    std::lock_guard<std::mutex> lock(mutex_);
    advanceLocked();
    if (!opened_) {
        return;
    }
    queuedFrames_ += frames;
}

double NullAudioOutput::playedSeconds() const {
    std::lock_guard<std::mutex> lock(mutex_);
    advanceLocked();
    const double rate = format_.sampleRate > 0 ? static_cast<double>(format_.sampleRate) : 48000.0;
    return playedFrames_ / rate;
}

// ===========================================================================
// PlaybackController
// ===========================================================================

struct PlaybackController::Impl {
    AudioFilesBase& audio;
    AudioOutput& output;
    double durationSeconds = 0.0;

    mutable std::mutex mutex;
    std::condition_variable wake;
    std::condition_variable seekDone;
    PlaybackState state = PlaybackState::Stopped;

    // Position anchor: output.playedSeconds() == 0 at anchorSeconds.
    double anchorSeconds = 0.0;

    // Pending seek request (visible to position() immediately).
    bool seekPending = false;
    double seekTarget = 0.0;

    // Seek currently being applied by the worker.
    bool applyingSeek = false;
    double applyingTarget = 0.0;

    // Worker-only state.
    std::unique_ptr<Decoder> decoder;
    std::size_t framesWritten = 0;
    bool decodeFinished = false;
    bool quit = false;

    std::thread worker;
    Listener listener;

    Impl(AudioFilesBase& audioRef, AudioOutput& outputRef) : audio(audioRef), output(outputRef) {
        durationSeconds = audio.totalSeconds();
        output.open(playbackTarget());
        worker = std::thread([this] { run(); });
    }

    ~Impl() {
        {
            std::lock_guard<std::mutex> lock(mutex);
            quit = true;
        }
        wake.notify_all();
        if (worker.joinable()) {
            worker.join();
        }
        try {
            output.close();
        } catch (...) { // NOLINT(bugprone-empty-catch)
        }
    }

    double clampPosition(double seconds) const {
        if (!std::isfinite(seconds)) {
            return 0.0;
        }
        return std::clamp(seconds, 0.0, std::max(0.0, durationSeconds));
    }

    void notifyListener() {
        Listener copy;
        PlaybackState current;
        {
            std::lock_guard<std::mutex> lock(mutex);
            copy = listener;
            current = state;
        }
        if (!copy) {
            return;
        }
        try {
            copy(PlaybackEvent{current});
        } catch (const std::exception& e) {
            try {
                Logging::Get()->warn("Playback listener threw: {}", e.what());
            } catch (...) { // NOLINT(bugprone-empty-catch)
            }
        } catch (...) { // NOLINT(bugprone-empty-catch)
        }
    }

    void setState(PlaybackState next) {
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (state == next) {
                return;
            }
            state = next;
        }
        wake.notify_all();
        notifyListener();
    }

    void run() {
        auto logger = Logging::Get();
        try {
            decoder = std::make_unique<Decoder>(audio, playbackTarget());
        } catch (const std::exception& e) {
            logger->error("Playback decoder initialization failed: {}", e.what());
            decoder.reset();
        }

        std::unique_lock<std::mutex> lock(mutex);
        while (!quit) {
            if (seekPending && decoder) {
                seekPending = false;
                applyingSeek = true;
                applyingTarget = seekTarget;
                const double target = applyingTarget;
                lock.unlock();
                bool ok = true;
                try {
                    decoder->seekTo(target);
                    output.flush();
                } catch (const std::exception& e) {
                    ok = false;
                    logger->error("Playback seek failed: target={:.2f}, error='{}'", target,
                                  e.what());
                }
                lock.lock();
                if (ok) {
                    anchorSeconds = target;
                    framesWritten = 0;
                    decodeFinished = target >= durationSeconds - kEndEpsilonSeconds;
                }
                applyingSeek = false;
                seekDone.notify_all();
                continue;
            }
            if (seekPending && !decoder) {
                seekPending = false;
            }

            if (state != PlaybackState::Playing) {
                wake.wait(lock, [this] {
                    return quit || seekPending || state == PlaybackState::Playing;
                });
                continue;
            }

            if (!decoder) {
                state = PlaybackState::Stopped;
                lock.unlock();
                notifyListener();
                lock.lock();
                continue;
            }

            const double played = output.playedSeconds();
            const double framesPerSecond = static_cast<double>(kPlaybackSampleRate);
            const double queuedSeconds =
                static_cast<double>(framesWritten) / framesPerSecond - played;

            if (decodeFinished && queuedSeconds <= kEndEpsilonSeconds) {
                lock.unlock();
                output.pause();
                setState(PlaybackState::Ended);
                lock.lock();
                continue;
            }

            if (queuedSeconds < kTargetBufferSeconds && !decodeFinished) {
                lock.unlock();
                bool failed = false;
                std::vector<float> samples;
                try {
                    samples = decoder->decodeNext(kFeedSeconds);
                } catch (const std::exception& e) {
                    failed = true;
                    logger->error("Playback decode failed: {}", e.what());
                }
                if (failed) {
                    lock.lock();
                    output.pause();
                    decodeFinished = true;
                    continue;
                }
                const std::size_t frames = samples.size() / kPlaybackChannels;
                if (frames > 0) {
                    try {
                        output.write(samples.data(), frames);
                    } catch (const std::exception& e) {
                        failed = true;
                        logger->error("Playback output write failed: {}", e.what());
                    }
                }
                lock.lock();
                if (failed) {
                    output.pause();
                    decodeFinished = true;
                    continue;
                }
                framesWritten += frames;
                if (samples.empty() || decoder->finished()) {
                    decodeFinished = true;
                }
                continue;
            }

            wake.wait_for(lock, kTick, [this] {
                return quit || seekPending || state != PlaybackState::Playing;
            });
        }

        // Make pending seek waiters return on shutdown.
        seekDone.notify_all();
    }
};

PlaybackController::PlaybackController(AudioFilesBase& audio, AudioOutput& output)
    : impl_(std::make_unique<Impl>(audio, output)) {}

PlaybackController::~PlaybackController() = default;

void PlaybackController::play() {
    bool started = false;
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        if (impl_->state == PlaybackState::Ended) {
            impl_->seekPending = true;
            impl_->seekTarget = 0.0;
            impl_->state = PlaybackState::Playing;
            started = true;
        } else if (impl_->state != PlaybackState::Playing) {
            impl_->state = PlaybackState::Playing;
            started = true;
        }
    }
    if (started) {
        impl_->output.start();
        impl_->wake.notify_all();
        impl_->notifyListener();
    }
}

void PlaybackController::pause() {
    bool paused = false;
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        if (impl_->state == PlaybackState::Playing) {
            impl_->state = PlaybackState::Paused;
            paused = true;
        }
    }
    if (paused) {
        impl_->output.pause();
        impl_->wake.notify_all();
        impl_->notifyListener();
    }
}

void PlaybackController::togglePlayPause() {
    if (isPlaying()) {
        pause();
    } else {
        play();
    }
}

void PlaybackController::stop() {
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        changed = impl_->state != PlaybackState::Stopped;
        impl_->state = PlaybackState::Stopped;
        impl_->seekPending = true;
        impl_->seekTarget = 0.0;
    }
    impl_->output.pause();
    impl_->wake.notify_all();
    if (changed) {
        impl_->notifyListener();
    }
}

void PlaybackController::seekTo(double seconds) {
    if (!std::isfinite(seconds)) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->seekTarget = impl_->clampPosition(seconds);
        impl_->seekPending = true;
        if (impl_->state == PlaybackState::Ended) {
            impl_->state = PlaybackState::Paused;
        }
    }
    impl_->wake.notify_all();
}

PlaybackState PlaybackController::state() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->state;
}

bool PlaybackController::isPlaying() const { return state() == PlaybackState::Playing; }

double PlaybackController::position() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (impl_->seekPending) {
        return impl_->clampPosition(impl_->seekTarget);
    }
    if (impl_->applyingSeek) {
        return impl_->clampPosition(impl_->applyingTarget);
    }
    const double position = impl_->anchorSeconds + impl_->output.playedSeconds();
    return impl_->clampPosition(position);
}

double PlaybackController::duration() const { return impl_->durationSeconds; }

void PlaybackController::setListener(Listener listener) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->listener = std::move(listener);
}

void PlaybackController::waitUntilSeekApplied() {
    std::unique_lock<std::mutex> lock(impl_->mutex);
    impl_->seekDone.wait(
        lock, [this] { return impl_->quit || (!impl_->seekPending && !impl_->applyingSeek); });
}
