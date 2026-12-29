#pragma once

/**
 * @file
 * @brief Focus-driven multi-book synchronization planner and progress API.
 * @addtogroup group_app_services
 * @{
 */

#include "reader/App/BookSession.hpp"
#include "reader/App/JobScheduler.hpp"
#include "reader/App/SyncPipeline.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

/// Stable book identifier used by the orchestrator (usually BookSession::bookDir()).
using BookId = std::string;

/// Which reading mode the user is currently in; determines the authoritative position.
enum class ReadingMode : std::uint8_t {
    Text,
    Audio,
};

/// Coarse synchronization state exposed to the UI.
enum class SyncState : std::uint8_t {
    Unavailable, // no usable text or audio
    Idle,        // not complete, no work currently scheduled
    Working,     // work is pending/running
    Complete,    // all audio ranges covered for current algorithm/model
    Degraded,    // some ranges failed/unresolved and remain retryable/exhausted
};

/// Current user focus: active book, reading mode and position.
struct Focus {
    BookId book;
    ReadingMode mode = ReadingMode::Text;
    TextPosition textPosition;
    double audioSeconds = 0.0;
    bool playing = false;
    double playbackRate = 1.0;
};

/// Coarse per-book progress safe to display in a progress bar/indicator.
struct SyncProgress {
    SyncState state = SyncState::Unavailable;
    double coveredSeconds = 0.0;
    double totalSeconds = 0.0;
    double fraction = 0.0;
    bool complete = false;
    int pendingJobs = 0;
};

/// Platform power source reported by the host UI/platform layer.
enum class PowerSource : std::uint8_t {
    Unknown,  // not reported; treated as unrestricted
    Battery,  // running on battery
    Charging, // plugged in / charging
};

/// Platform power/idle state used to gate background (P2/P3) work on mobile.
struct PlatformPowerState {
    PowerSource source = PowerSource::Unknown;
    /// True when the device/app is idle (screen off or no recent interaction).
    bool idle = false;
    /// True when the OS battery-saver/low-power mode is active.
    bool lowPowerMode = false;
};

/// Orchestrator configuration.
struct OrchestratorConfig {
    SyncPipeline::Config sync;

    /// Shared worker/text budget hints (JobScheduler owns actual worker threads).
    std::size_t workerCount = 0;
    /// Shared global transcriber pool size; 0 uses sync.maxTranscribers or 1.
    std::size_t maxTranscribers = 0;

    double prefetchAheadSeconds = 180.0;
    double prefetchBehindSeconds = 30.0;
    double focusWindowSeconds = 90.0;
    double idleBatchSeconds = 300.0;
    bool processOtherBooksWhenIdle = true;
    double positionDebounceMs = 400.0;

    /// Maximum retries after the initial failed/unresolved attempt of a chunk.
    int maxChunkRetries = 2;

    /// When true, background (P2/P3) work is additionally gated by the
    /// platform power state reported through setPlatformPowerState(): on
    /// battery it only runs while idle, and low-power mode disables it.
    /// Foreground (P0/P1) work is never gated. Disabled by default so desktop
    /// callers keep processing unless they opt in.
    bool gateBackgroundOnPower = false;
};

/// Coarse event emitted by SyncOrchestrator. Listeners may run on worker threads.
struct OrchestratorEvent {
    enum class Type : std::uint8_t {
        Progress,
        BookCompleted,
        BookDegraded,
        AnchorMapUpdated,
    };
    Type type = Type::Progress;
    BookId book;
    SyncProgress progress;
};

/**
 * @brief Multi-book synchronization orchestrator driven by the user's current focus.
 *
 * Hides chunks, decoders, Whisper pools, alignment windows, coverage records and
 * job IDs. Callers report user focus/requests and read coarse progress/events;
 * actual sync maps remain available through BookSession/SyncService.
 *
 * All methods are thread-safe. Focus/destination methods are cheap and
 * non-blocking; heavy work runs through the supplied JobScheduler and a shared
 * TranscriberPool across all attached books.
 */
class SyncOrchestrator {
  public:
    using TranscriberFactory = SyncPipeline::TranscriberFactory;
    using Listener = std::function<void(const OrchestratorEvent&)>;

    SyncOrchestrator(JobScheduler& scheduler, OrchestratorConfig config,
                     TranscriberFactory transcriberFactory);
    ~SyncOrchestrator();

    SyncOrchestrator(const SyncOrchestrator&) = delete;
    SyncOrchestrator& operator=(const SyncOrchestrator&) = delete;

    // ---- Book lifecycle -------------------------------------------------

    /// Attaches an already-prepared BookSession. The session must outlive its work.
    void attachBook(const BookId& book, BookSession& session);
    /// Cancels this book's orchestrator work and removes it from the registry.
    void detachBook(const BookId& book);
    /// Rebuilds indexes/plans after text, audio or metadata changes.
    void refreshBook(const BookId& book);

    /// Enables/disables P2/P3 background processing (P0/P1 focus work still runs).
    void setBackgroundProcessing(bool enabled);

    /// Reports platform power/idle state used when gateBackgroundOnPower is on.
    /// Thread-safe and cheap; triggers replanning (cancels gated background work).
    void setPlatformPowerState(const PlatformPowerState& state);
    PlatformPowerState platformPowerState() const;

    /// True when background processing is enabled by the user and allowed by
    /// the current platform power policy.
    bool backgroundProcessingActive() const;

    // ---- User intent ----------------------------------------------------

    /// Current user location/mode. Coalesces duplicate/chunk-local updates.
    void setFocus(const Focus& focus);
    void clearFocus();

    /// Explicit destination request (jump/search hit/Synchronize/Recognize).
    void requestSyncAt(const BookId& book, const TextPosition& position);
    void requestSyncAroundAudio(const BookId& book, double audioSeconds);

    /// Cancels pending/running work for one book and pauses its planning until
    /// the next focus/request/refresh. Returns the number of cancelled chunks.
    std::size_t cancelBook(const BookId& book);

    // ---- Status ---------------------------------------------------------

    SyncProgress progress(const BookId& book) const;
    bool isCovered(const BookId& book, double startSeconds, double endSeconds) const;
    std::vector<BookId> unfinishedBooks() const;

    // ---- Events ---------------------------------------------------------

    int subscribe(Listener listener);
    void unsubscribe(int listenerId);

    /// Cancels all orchestrator work and waits for running jobs to unwind.
    void shutdown();

  private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

/** @} */ // group_app_services
