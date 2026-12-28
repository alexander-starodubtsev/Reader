#pragma once

/**
 * @file
 * @brief Decode-ahead playback controller and audio output abstraction.
 * @addtogroup group_app_services
 * @{
 */

#include "reader/Audio/AudioFilesBase.hpp"
#include "reader/Audio/AudioTarget.hpp"

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>

/**
 * @brief Audio output sink abstraction used by PlaybackController.
 *
 * Implementations must be thread-safe: controller methods may call write(),
 * playedSeconds() and pause()/flush() from its worker or calling threads.
 * Samples are interleaved 32-bit float frames in the format passed to open().
 * The actual platform output adapter (CoreAudio/AAudio/ALSA/WebAudio/etc.) is
 * provided by the UI platform layer; NullAudioOutput is used for headless
 * operation and tests.
 */
class AudioOutput {
  public:
    virtual ~AudioOutput() = default;

    /// Opens the device for the given format.
    virtual void open(const AudioTarget& format) = 0;
    /// Closes the device.
    virtual void close() = 0;
    /// Starts/resumes consuming queued samples and advancing the played clock.
    virtual void start() = 0;
    /// Pauses consumption; the played clock stops advancing.
    virtual void pause() = 0;
    /// Drops queued samples and resets playedSeconds() to 0.
    virtual void flush() = 0;
    /// Enqueues interleaved float samples (frames = samples per channel).
    virtual void write(const float* samples, std::size_t frames) = 0;
    /// Seconds of audio consumed since the last flush (monotonic while started).
    virtual double playedSeconds() const = 0;
};

/**
 * @brief Headless output that discards audio and advances a real-time clock.
 *
 * Useful for desktop CLI/tests without an audio device. It models a queue:
 * the played clock advances only while started and while queued frames exist.
 */
class NullAudioOutput final : public AudioOutput {
  public:
    NullAudioOutput() = default;

    void open(const AudioTarget& format) override;
    void close() override;
    void start() override;
    void pause() override;
    void flush() override;
    void write(const float* samples, std::size_t frames) override;
    double playedSeconds() const override;

  private:
    void advanceLocked() const;

    mutable std::mutex mutex_;
    AudioTarget format_;
    bool opened_ = false;
    bool running_ = false;
    mutable std::size_t queuedFrames_ = 0;
    mutable double playedFrames_ = 0.0;
    mutable std::chrono::steady_clock::time_point lastUpdate_ = std::chrono::steady_clock::now();
};

enum class PlaybackState : std::uint8_t {
    Stopped,
    Playing,
    Paused,
    Ended,
};

struct PlaybackEvent {
    PlaybackState state = PlaybackState::Stopped;
};

/**
 * @brief Plays an audiobook through an AudioOutput with async seeking.
 *
 * Decodes 48 kHz stereo float PCM via the existing FFmpeg Decoder in a worker
 * thread, keeps a small buffered lead and reports position from the output
 * device clock (anchor + playedSeconds). Seeking and stop are asynchronous: the
 * requested position is visible immediately and the decoder seek/flush happens
 * on the worker thread.
 *
 * Playback speed control is not implemented yet (always 1.0x).
 *
 * The controller must be destroyed before its AudioFilesBase/AudioOutput.
 * Listeners may be invoked from the calling thread or the worker thread.
 */
class PlaybackController {
  public:
    using Listener = std::function<void(const PlaybackEvent&)>;

    /// @param audio Prepared AudioFilesBase (must outlive the controller).
    /// @param output Output sink (must outlive the controller).
    PlaybackController(AudioFilesBase& audio, AudioOutput& output);
    ~PlaybackController();

    PlaybackController(const PlaybackController&) = delete;
    PlaybackController& operator=(const PlaybackController&) = delete;

    /// Starts or resumes playback; restarts from 0 when at the end.
    void play();
    void pause();
    void togglePlayPause();
    /// Stops playback and rewinds to the beginning.
    void stop();
    /// Requests an asynchronous seek to an absolute audiobook time (clamped).
    void seekTo(double seconds);

    PlaybackState state() const;
    bool isPlaying() const;

    /// Current absolute playback time in seconds. Reflects pending seeks at once.
    double position() const;
    /// Total audiobook duration in seconds.
    double duration() const;

    void setListener(Listener listener);

    /// Blocks until the most recent seek request has been applied (tests/shutdown).
    void waitUntilSeekApplied();

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/** @} */ // group_app_services
