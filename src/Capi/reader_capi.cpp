#include "reader/capi/reader_capi.h"

#include "JsonWriter.hpp"
#include "reader/App/BookSession.hpp"
#include "reader/App/JobScheduler.hpp"
#include "reader/App/LanguageDetection.hpp"
#include "reader/App/LibraryService.hpp"
#include "reader/App/PlaybackController.hpp"
#include "reader/App/SyncOrchestrator.hpp"
#include "reader/App/SyncPipeline.hpp"
#include "reader/App/Transcriber.hpp"
#include "reader/Logging/logging.hpp"

#include "whisper.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

thread_local std::string g_lastError;

void setError(const std::string& message) { g_lastError = message; }

template <typename Fn> auto guard(const char* where, Fn&& fn) -> decltype(fn()) {
    g_lastError.clear();
    try {
        return fn();
    } catch (const std::exception& e) {
        setError(std::string(where) + ": " + e.what());
    } catch (...) {
        setError(std::string(where) + ": unknown error");
    }
    using Result = decltype(fn());
    if constexpr (std::is_pointer_v<Result>) {
        return nullptr;
    } else if constexpr (std::is_same_v<Result, double>) {
        return std::numeric_limits<double>::quiet_NaN();
    } else {
        return Result{};
    }
}

char* copyString(const std::string& text) {
    char* out = static_cast<char*>(std::malloc(text.size() + 1));
    if (out == nullptr) {
        setError("out of memory");
        return nullptr;
    }
    std::memcpy(out, text.data(), text.size());
    out[text.size()] = '\0';
    return out;
}

std::string safe(const char* value) {
    return value != nullptr ? std::string(value) : std::string();
}

std::string normalizeLanguageCode(const std::string& language) {
    if (language.empty()) {
        return {};
    }
    std::string code = language;
    std::transform(code.begin(), code.end(), code.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (whisper_lang_id(code.c_str()) < 0) {
        throw std::invalid_argument("Unknown language code: '" + language + "'");
    }
    return code;
}

void ensureLogging() {
    if (spdlog::get("app") != nullptr) {
        return;
    }
    try {
        Logging::Init();
    } catch (...) {
        try {
            auto logger = std::make_shared<spdlog::logger>("app");
            spdlog::register_logger(logger);
            spdlog::set_default_logger(logger);
        } catch (...) { // NOLINT(bugprone-empty-catch)
        }
    }
}

const char* syncStateName(SyncState state) {
    switch (state) {
    case SyncState::Unavailable:
        return "unavailable";
    case SyncState::Idle:
        return "idle";
    case SyncState::Working:
        return "working";
    case SyncState::Complete:
        return "complete";
    case SyncState::Degraded:
        return "degraded";
    }
    return "unavailable";
}

std::string syncProgressJson(const SyncProgress& progress) {
    std::string out = "{";
    out += "\"state\":";
    out += capi_json::quote(syncStateName(progress.state));
    out += ",\"coveredSeconds\":" + capi_json::number(progress.coveredSeconds);
    out += ",\"totalSeconds\":" + capi_json::number(progress.totalSeconds);
    out += ",\"fraction\":" + capi_json::number(progress.fraction);
    out += ",\"complete\":" + std::string(capi_json::boolean(progress.complete));
    out += ",\"pendingJobs\":" + std::to_string(progress.pendingJobs);
    out += "}";
    return out;
}

const char* playbackStateName(PlaybackState state) {
    switch (state) {
    case PlaybackState::Stopped:
        return "stopped";
    case PlaybackState::Playing:
        return "playing";
    case PlaybackState::Paused:
        return "paused";
    case PlaybackState::Ended:
        return "ended";
    }
    return "stopped";
}

std::string positionJson(const TextPosition& position) {
    std::string out = "{";
    out += "\"nodeId\":" + std::to_string(position.nodeId);
    out += ",\"tokenIndex\":" + std::to_string(position.tokenIndex);
    out += ",\"globalTokenIndex\":" + std::to_string(position.globalTokenIndex);
    out += ",\"charOffset\":" + std::to_string(position.charOffset);
    out += "}";
    return out;
}

std::string bookJson(const LibraryBook& book) {
    std::string out = "{";
    out += "\"id\":" + std::to_string(book.id);
    out += ",\"bookDir\":" + capi_json::quote(book.bookDir);
    out += ",\"title\":" + capi_json::quote(book.title);
    out += ",\"author\":" + capi_json::quote(book.author);
    out += ",\"textPath\":" + capi_json::quote(book.textPath);
    out += ",\"textFormat\":" + capi_json::quote(book.textFormat);
    out += ",\"addedAt\":" + std::to_string(book.addedAt);
    out += ",\"lastOpenedAt\":" + std::to_string(book.lastOpenedAt);
    out += "}";
    return out;
}

std::string importResultJson(const TextImportResult& result) {
    std::string out = "{";
    out += "\"imported\":" + std::string(capi_json::boolean(result.imported));
    out += ",\"unchanged\":" + std::string(capi_json::boolean(result.unchanged));
    out += ",\"contentHash\":" + capi_json::quote(result.contentHash);
    out += ",\"nodeCount\":" + std::to_string(result.nodeCount);
    out += ",\"tokenCount\":" + std::to_string(result.tokenCount);
    out += ",\"displayLength\":" + std::to_string(result.displayLength);
    out += "}";
    return out;
}

std::string nodeJson(const TextNode& node) {
    std::string out = "{";
    out += "\"id\":" + std::to_string(node.id);
    out += ",\"parentId\":" + std::to_string(node.parentId);
    out += ",\"orderIndex\":" + std::to_string(node.orderIndex);
    out += ",\"kind\":" + std::to_string(static_cast<int>(node.kind));
    out += ",\"kindName\":";
    out += capi_json::quote(capi_json::nodeKindName(static_cast<int>(node.kind)));
    out += ",\"depth\":" + std::to_string(node.depth);
    out += ",\"displayStart\":" + std::to_string(node.displayStart);
    out += ",\"displayEnd\":" + std::to_string(node.displayEnd);
    out += ",\"text\":" + capi_json::quote(node.displayText);
    out += "}";
    return out;
}

std::string documentJson(const TextDocument& doc) {
    std::string out = "{";
    out += "\"sourcePath\":" + capi_json::quote(doc.sourcePath);
    out += ",\"sourceFormat\":" + capi_json::quote(doc.sourceFormat);
    out += ",\"contentHash\":" + capi_json::quote(doc.contentHash);
    out += ",\"nodeCount\":" + std::to_string(doc.nodeCount);
    out += ",\"tokenCount\":" + std::to_string(doc.tokenCount);
    out += ",\"displayLength\":" + std::to_string(doc.displayLength);
    out += ",\"updatedAt\":" + std::to_string(doc.updatedAt);
    out += "}";
    return out;
}

struct ReaderEvent {
    uint64_t seq = 0;
    int type = 0;
    int64_t bookId = 0;
    std::string playbackState;
    std::string progressJson;
};

enum EventType : uint8_t {
    EventTextImported = 0,
    EventSyncMapChanged = 1,
    EventPositionChanged = 2,
    EventPlaybackState = 3,
    EventSyncProgress = 4,
    EventBookCompleted = 5,
    EventBookDegraded = 6,
    EventAnchorMapUpdated = 7,
};

const char* eventTypeName(int type) {
    switch (type) {
    case EventTextImported:
        return "text_imported";
    case EventSyncMapChanged:
        return "sync_map_changed";
    case EventPositionChanged:
        return "position_changed";
    case EventPlaybackState:
        return "playback_state";
    case EventSyncProgress:
        return "sync_progress";
    case EventBookCompleted:
        return "book_completed";
    case EventBookDegraded:
        return "book_degraded";
    case EventAnchorMapUpdated:
        return "anchor_map_updated";
    default:
        return "unknown";
    }
}

void pushEvent(ReaderEngine* engine, int type, int64_t bookId, std::string playbackState);

} // namespace

struct ReaderBook {
    ReaderEngine* engine = nullptr;
    int64_t bookId = 0;
    LibraryBook record;
    std::unique_ptr<BookSession> session;
    std::unique_ptr<NullAudioOutput> output;
    std::unique_ptr<PlaybackController> playback;
    int listenerId = 0;

    ~ReaderBook();
};

struct ReaderEngine {
    std::string modelPath;
    std::string language;
    SyncPipeline::Config pipelineConfig;
    bool gateBackgroundOnPower = false;
    bool backgroundEnabled = true;
    std::unique_ptr<LibraryService> library;
    std::unique_ptr<JobScheduler> scheduler;
    std::unique_ptr<SyncOrchestrator> orchestrator;
    int orchestratorListenerId = 0;

    std::mutex mutex;
    std::map<ReaderBook*, std::unique_ptr<ReaderBook>> books;
    std::map<std::string, int64_t> bookDirIds;
    std::deque<ReaderEvent> events;
    uint64_t eventSeq = 0;

    static constexpr std::size_t kMaxQueuedEvents = 1024;

    ~ReaderEngine() {
        std::map<ReaderBook*, std::unique_ptr<ReaderBook>> victims;
        {
            std::lock_guard<std::mutex> lock(mutex);
            victims.swap(books);
            bookDirIds.clear();
        }
        if (orchestrator) {
            orchestrator->shutdown();
            if (orchestratorListenerId != 0) {
                orchestrator->unsubscribe(orchestratorListenerId);
                orchestratorListenerId = 0;
            }
        }
        // Detach/close books while the orchestrator and scheduler still exist.
        victims.clear();
        orchestrator.reset();
        scheduler.reset();
        library.reset();
    }
};

ReaderBook::~ReaderBook() {
    if (playback) {
        playback->setListener(nullptr);
    }
    if (session && listenerId != 0) {
        session->unsubscribe(listenerId);
    }
    const std::string dir = session ? session->bookDir() : std::string();
    if (engine != nullptr && engine->orchestrator != nullptr && !dir.empty()) {
        engine->orchestrator->detachBook(dir);
        std::lock_guard<std::mutex> lock(engine->mutex);
        if (auto it = engine->bookDirIds.find(dir);
            it != engine->bookDirIds.end() && it->second == bookId) {
            engine->bookDirIds.erase(it);
        }
    }
    playback.reset();
    output.reset();
    session.reset();
}

namespace {

void pushEvent(ReaderEngine* engine, int type, int64_t bookId, std::string playbackState) {
    if (engine == nullptr) {
        return;
    }
    std::lock_guard<std::mutex> lock(engine->mutex);
    ReaderEvent event;
    event.seq = ++engine->eventSeq;
    event.type = type;
    event.bookId = bookId;
    event.playbackState = std::move(playbackState);
    engine->events.push_back(std::move(event));
    while (engine->events.size() > ReaderEngine::kMaxQueuedEvents) {
        engine->events.pop_front();
    }
}

void pushOrchestratorEvent(ReaderEngine* engine, const OrchestratorEvent& orchestratorEvent) {
    if (engine == nullptr) {
        return;
    }
    int type = EventSyncProgress;
    switch (orchestratorEvent.type) {
    case OrchestratorEvent::Type::Progress:
        type = EventSyncProgress;
        break;
    case OrchestratorEvent::Type::BookCompleted:
        type = EventBookCompleted;
        break;
    case OrchestratorEvent::Type::BookDegraded:
        type = EventBookDegraded;
        break;
    case OrchestratorEvent::Type::AnchorMapUpdated:
        type = EventAnchorMapUpdated;
        break;
    }
    std::lock_guard<std::mutex> lock(engine->mutex);
    const auto bookIt = engine->bookDirIds.find(orchestratorEvent.book);
    if (bookIt == engine->bookDirIds.end()) {
        return;
    }
    ReaderEvent event;
    event.seq = ++engine->eventSeq;
    event.type = type;
    event.bookId = bookIt->second;
    if (type == EventSyncProgress || type == EventBookCompleted || type == EventBookDegraded) {
        event.progressJson = syncProgressJson(orchestratorEvent.progress);
    }
    engine->events.push_back(std::move(event));
    while (engine->events.size() > ReaderEngine::kMaxQueuedEvents) {
        engine->events.pop_front();
    }
}

std::unique_ptr<ReaderBook> openBookLocked(ReaderEngine* engine, const LibraryBook& record) {
    ensureLogging();

    auto book = std::make_unique<ReaderBook>();
    book->engine = engine;
    book->bookId = record.id;
    book->record = record;
    book->session = std::make_unique<BookSession>(record.bookDir);

    // Cache/DB first (required), then optional audio metadata and text source.
    book->session->prepare(false);
    if (!record.textPath.empty()) {
        try {
            book->session->importTextFile(record.textPath, record.textFormat);
        } catch (const std::exception& e) {
            spdlog::warn("CAPI: text source import failed for book {}: {}", record.id, e.what());
        }
    }
    try {
        book->session->prepare(true);
    } catch (const std::exception& e) {
        spdlog::warn("CAPI: audio preparation failed for book {}: {}", record.id, e.what());
    }

    book->listenerId = book->session->subscribe([engine, bookId = record.id](const BookEvent& ev) {
        int type = EventPositionChanged;
        switch (ev.type) {
        case BookEventType::TextImported:
            type = EventTextImported;
            break;
        case BookEventType::SyncMapChanged:
            type = EventSyncMapChanged;
            break;
        case BookEventType::PositionChanged:
            type = EventPositionChanged;
            break;
        }
        pushEvent(engine, type, bookId, {});
    });

    auto* audio = book->session->audio();
    const double duration = book->session->audioDuration();
    if (audio != nullptr && duration > 0.0) {
        try {
            book->output = std::make_unique<NullAudioOutput>();
            book->playback = std::make_unique<PlaybackController>(*audio, *book->output);
            book->playback->setListener([engine, bookId = record.id](const PlaybackEvent& ev) {
                pushEvent(engine, EventPlaybackState, bookId, playbackStateName(ev.state));
            });
        } catch (const std::exception& e) {
            spdlog::warn("CAPI: playback unavailable for book {}: {}", record.id, e.what());
            book->playback.reset();
            book->output.reset();
        }
    }

    return book;
}

ReaderBook* registerBook(ReaderEngine* engine, std::unique_ptr<ReaderBook> book) {
    ReaderBook* raw = book.get();
    const std::string bookDir = raw->session->bookDir();
    {
        std::lock_guard<std::mutex> lock(engine->mutex);
        engine->books.emplace(raw, std::move(book));
        engine->bookDirIds[bookDir] = raw->bookId;
    }
    if (engine->orchestrator) {
        engine->orchestrator->attachBook(bookDir, *raw->session);
    }
    return raw;
}

void reportTextFocus(ReaderBook* book, const TextPosition& position) {
    if (book == nullptr || book->engine == nullptr || book->session == nullptr ||
        book->engine->orchestrator == nullptr || book->engine->modelPath.empty()) {
        return;
    }
    Focus focus;
    focus.book = book->session->bookDir();
    focus.mode = ReadingMode::Text;
    focus.textPosition = position;
    if (book->playback) {
        focus.playing = book->playback->isPlaying();
        focus.audioSeconds = book->playback->position();
    }
    book->engine->orchestrator->setFocus(focus);
}

void reportAudioFocus(ReaderBook* book, double seconds) {
    if (book == nullptr || book->engine == nullptr || book->session == nullptr ||
        book->engine->orchestrator == nullptr || book->engine->modelPath.empty()) {
        return;
    }
    Focus focus;
    focus.book = book->session->bookDir();
    focus.mode = ReadingMode::Audio;
    focus.audioSeconds = std::isfinite(seconds) ? std::max(0.0, seconds) : 0.0;
    if (book->playback) {
        focus.playing = book->playback->isPlaying();
    }
    book->engine->orchestrator->setFocus(focus);
}

std::string sentenceSnapshotJson(BookSession& session, const TextPosition& position) {
    auto node = session.node(position.nodeId);
    if (!node) {
        return "null";
    }
    const TextNode* sentence = &*node;
    const TextNode* parent = nullptr;
    std::optional<TextNode> parentStorage;
    if (sentence->parentId > 0) {
        parentStorage = session.node(sentence->parentId);
        if (parentStorage) {
            parent = &*parentStorage;
        }
    }
    size_t relativeStart = 0;
    size_t relativeEnd = sentence->displayText.size();
    if (parent != nullptr) {
        relativeStart = sentence->displayStart >= parent->displayStart
                            ? sentence->displayStart - parent->displayStart
                            : 0;
        relativeEnd = sentence->displayEnd >= parent->displayStart
                          ? sentence->displayEnd - parent->displayStart
                          : relativeEnd;
        relativeEnd = std::min(relativeEnd, parent->displayText.size());
        relativeStart = std::min(relativeStart, relativeEnd);
    }

    std::string out = "{";
    out += "\"id\":" + std::to_string(sentence->id);
    out += ",\"parentId\":" + std::to_string(sentence->parentId);
    out += ",\"kind\":" + std::to_string(static_cast<int>(sentence->kind));
    out += ",\"kindName\":";
    out += capi_json::quote(capi_json::nodeKindName(static_cast<int>(sentence->kind)));
    out += ",\"displayStart\":" + std::to_string(sentence->displayStart);
    out += ",\"displayEnd\":" + std::to_string(sentence->displayEnd);
    out += ",\"relativeStart\":" + std::to_string(relativeStart);
    out += ",\"relativeEnd\":" + std::to_string(relativeEnd);
    out += ",\"text\":" + capi_json::quote(sentence->displayText);
    out += "}";
    return out;
}

} // namespace

extern "C" {

unsigned int reader_capi_abi_version(void) { return READER_CAPI_ABI_VERSION; }

const char* reader_last_error(void) { return g_lastError.c_str(); }

void reader_free(char* text) { std::free(text); }

ReaderEngine* reader_engine_create(const ReaderEngineConfig* config) {
    return guard("reader_engine_create", [&]() -> ReaderEngine* {
        ensureLogging();
        if (config == nullptr) {
            throw std::runtime_error("config is null");
        }
        const std::string dbPath = safe(config->library_db_path);
        if (dbPath.empty()) {
            throw std::runtime_error("library_db_path is required");
        }

        auto engine = std::make_unique<ReaderEngine>();
        engine->modelPath = safe(config->model_path);
        engine->language = safe(config->language);

        engine->pipelineConfig = SyncPipeline::Config{};
        engine->pipelineConfig.modelPath = engine->modelPath;
        engine->pipelineConfig.language = engine->language;
        if (std::isfinite(config->chunk_seconds) && config->chunk_seconds > 0.0) {
            engine->pipelineConfig.chunkSeconds = config->chunk_seconds;
        }
        const int32_t maxTranscribers =
            config->max_transcribers > 0 ? std::min(config->max_transcribers, int32_t{16}) : 1;
        engine->pipelineConfig.maxTranscribers = static_cast<std::size_t>(maxTranscribers);

        const std::size_t workers =
            config->worker_count > 0
                ? std::min<std::size_t>(static_cast<std::size_t>(config->worker_count), 64)
                : 0;
        engine->library = std::make_unique<LibraryService>(dbPath);
        engine->library->prepare();
        engine->scheduler = std::make_unique<JobScheduler>(workers);

        OrchestratorConfig orchestratorConfig;
        orchestratorConfig.sync = engine->pipelineConfig;
        orchestratorConfig.workerCount = workers;
        orchestratorConfig.maxTranscribers = static_cast<std::size_t>(maxTranscribers);
        engine->gateBackgroundOnPower = config->gate_background_on_power != 0;
        orchestratorConfig.gateBackgroundOnPower = engine->gateBackgroundOnPower;
        const std::string modelPath = engine->modelPath;
        auto factory = [modelPath]() -> std::unique_ptr<Transcriber> {
            if (modelPath.empty()) {
                throw std::runtime_error("sync model path is not configured");
            }
            return makeWhisperTranscriber(modelPath);
        };
        engine->orchestrator = std::make_unique<SyncOrchestrator>(
            *engine->scheduler, orchestratorConfig, std::move(factory));
        if (engine->modelPath.empty()) {
            // No Whisper model: keep the orchestrator attached for progress,
            // but do not let focus/idle planning create failing jobs.
            engine->backgroundEnabled = false;
            engine->orchestrator->setBackgroundProcessing(false);
        }
        ReaderEngine* rawEngine = engine.get();
        engine->orchestratorListenerId =
            engine->orchestrator->subscribe([rawEngine](const OrchestratorEvent& event) {
                pushOrchestratorEvent(rawEngine, event);
            });
        return engine.release();
    });
}

void reader_engine_destroy(ReaderEngine* engine) {
    if (engine == nullptr) {
        return;
    }
    g_lastError.clear();
    delete engine;
}

char* reader_engine_job_stats_json(ReaderEngine* engine) {
    return guard("reader_engine_job_stats_json", [&]() -> char* {
        if (engine == nullptr) {
            throw std::runtime_error("engine is null");
        }
        std::string out = "{";
        out += "\"pending\":" + std::to_string(engine->scheduler->pendingCount());
        out += ",\"running\":" + std::to_string(engine->scheduler->runningCount());
        out += ",\"workers\":" + std::to_string(engine->scheduler->workerCount());
        out += ",\"activeBook\":" + capi_json::quote(engine->scheduler->activeBook());
        out += "}";
        return copyString(out);
    });
}

int reader_engine_set_background_processing(ReaderEngine* engine, int32_t enabled) {
    return guard("reader_engine_set_background_processing", [&]() -> int {
        if (engine == nullptr || engine->orchestrator == nullptr) {
            throw std::runtime_error("engine is null");
        }
        const bool active = enabled != 0 && !engine->modelPath.empty();
        engine->backgroundEnabled = active;
        engine->orchestrator->setBackgroundProcessing(active);
        return 1;
    });
}

int reader_engine_set_platform_power_state(ReaderEngine* engine, int32_t power_source, int32_t idle,
                                           int32_t low_power_mode) {
    return guard("reader_engine_set_platform_power_state", [&]() -> int {
        if (engine == nullptr || engine->orchestrator == nullptr) {
            throw std::runtime_error("engine is null");
        }
        PlatformPowerState state;
        switch (power_source) {
        case 0:
            state.source = PowerSource::Unknown;
            break;
        case 1:
            state.source = PowerSource::Battery;
            break;
        case 2:
            state.source = PowerSource::Charging;
            break;
        default:
            throw std::runtime_error("invalid power source");
        }
        state.idle = idle != 0;
        state.lowPowerMode = low_power_mode != 0;
        engine->orchestrator->setPlatformPowerState(state);
        return 1;
    });
}

char* reader_engine_power_state_json(ReaderEngine* engine) {
    return guard("reader_engine_power_state_json", [&]() -> char* {
        if (engine == nullptr || engine->orchestrator == nullptr) {
            throw std::runtime_error("engine is null");
        }
        const PlatformPowerState state = engine->orchestrator->platformPowerState();
        const char* source = "unknown";
        if (state.source == PowerSource::Battery) {
            source = "battery";
        } else if (state.source == PowerSource::Charging) {
            source = "charging";
        }
        std::string out = "{";
        out += "\"powerSource\":";
        out += capi_json::quote(source);
        out += ",\"idle\":" + std::string(capi_json::boolean(state.idle));
        out += ",\"lowPowerMode\":" + std::string(capi_json::boolean(state.lowPowerMode));
        out += ",\"gateBackgroundOnPower\":" +
               std::string(capi_json::boolean(engine->gateBackgroundOnPower));
        out += ",\"backgroundProcessing\":" +
               std::string(capi_json::boolean(engine->backgroundEnabled));
        out += ",\"backgroundActive\":" +
               std::string(capi_json::boolean(engine->orchestrator->backgroundProcessingActive()));
        out += "}";
        return copyString(out);
    });
}

char* reader_engine_poll_events_json(ReaderEngine* engine) {
    return guard("reader_engine_poll_events_json", [&]() -> char* {
        if (engine == nullptr) {
            throw std::runtime_error("engine is null");
        }
        std::vector<ReaderEvent> drained;
        {
            std::lock_guard<std::mutex> lock(engine->mutex);
            drained.assign(engine->events.begin(), engine->events.end());
            engine->events.clear();
        }
        std::string out = "[";
        for (std::size_t i = 0; i < drained.size(); ++i) {
            const auto& event = drained[i];
            if (i > 0) {
                out += ",";
            }
            out += "{";
            out += "\"seq\":" + std::to_string(event.seq);
            out += ",\"type\":" + capi_json::quote(eventTypeName(event.type));
            out += ",\"bookId\":" + std::to_string(event.bookId);
            if (event.type == EventPlaybackState) {
                out += ",\"playbackState\":" + capi_json::quote(event.playbackState);
            }
            if (!event.progressJson.empty()) {
                out += ",\"progress\":" + event.progressJson;
            }
            out += "}";
        }
        out += "]";
        return copyString(out);
    });
}

char* reader_library_list_json(ReaderEngine* engine) {
    return guard("reader_library_list_json", [&]() -> char* {
        if (engine == nullptr) {
            throw std::runtime_error("engine is null");
        }
        const auto books = engine->library->listBooks();
        std::string out = "[";
        for (std::size_t i = 0; i < books.size(); ++i) {
            if (i > 0) {
                out += ",";
            }
            out += bookJson(books[i]);
        }
        out += "]";
        return copyString(out);
    });
}

char* reader_library_add_json(ReaderEngine* engine, const char* book_dir, const char* title,
                              const char* author) {
    return guard("reader_library_add_json", [&]() -> char* {
        if (engine == nullptr) {
            throw std::runtime_error("engine is null");
        }
        const auto book = engine->library->addBook(safe(book_dir), safe(title), safe(author));
        return copyString(bookJson(book));
    });
}

int reader_library_update(ReaderEngine* engine, int64_t book_id, const char* title,
                          const char* author) {
    return guard("reader_library_update", [&]() -> int {
        if (engine == nullptr) {
            throw std::runtime_error("engine is null");
        }
        return engine->library->updateMetadata(book_id, safe(title), safe(author)) ? 1 : 0;
    });
}

int reader_library_set_text_source(ReaderEngine* engine, int64_t book_id, const char* text_path,
                                   const char* format) {
    return guard("reader_library_set_text_source", [&]() -> int {
        if (engine == nullptr) {
            throw std::runtime_error("engine is null");
        }
        return engine->library->setTextSource(book_id, safe(text_path), safe(format)) ? 1 : 0;
    });
}

int reader_library_remove(ReaderEngine* engine, int64_t book_id) {
    return guard("reader_library_remove", [&]() -> int {
        if (engine == nullptr) {
            throw std::runtime_error("engine is null");
        }
        return engine->library->removeBook(book_id) ? 1 : 0;
    });
}

ReaderBook* reader_book_open(ReaderEngine* engine, int64_t book_id) {
    return guard("reader_book_open", [&]() -> ReaderBook* {
        if (engine == nullptr) {
            throw std::runtime_error("engine is null");
        }
        auto record = engine->library->book(book_id);
        if (!record) {
            throw std::runtime_error("book " + std::to_string(book_id) + " not found");
        }
        auto book = openBookLocked(engine, *record);
        engine->library->touchOpened(book_id);
        return registerBook(engine, std::move(book));
    });
}

ReaderBook* reader_book_open_dir(ReaderEngine* engine, const char* book_dir, const char* title,
                                 const char* author) {
    return guard("reader_book_open_dir", [&]() -> ReaderBook* {
        if (engine == nullptr) {
            throw std::runtime_error("engine is null");
        }
        const auto record = engine->library->addBook(safe(book_dir), safe(title), safe(author));
        auto book = openBookLocked(engine, record);
        engine->library->touchOpened(record.id);
        return registerBook(engine, std::move(book));
    });
}

void reader_book_close(ReaderBook* book) {
    if (book == nullptr) {
        return;
    }
    g_lastError.clear();
    ReaderEngine* engine = book->engine;
    std::unique_ptr<ReaderBook> victim;
    {
        std::lock_guard<std::mutex> lock(engine->mutex);
        auto it = engine->books.find(book);
        if (it != engine->books.end()) {
            victim = std::move(it->second);
            engine->books.erase(it);
        }
    }
    victim.reset();
}

int64_t reader_book_id(const ReaderBook* book) { return book != nullptr ? book->bookId : 0; }

char* reader_book_info_json(ReaderBook* book) {
    return guard("reader_book_info_json", [&]() -> char* {
        if (book == nullptr || !book->session) {
            throw std::runtime_error("book is null");
        }
        auto& session = *book->session;
        std::string out = "{";
        out += "\"bookId\":" + std::to_string(book->bookId);
        out += ",\"bookDir\":" + capi_json::quote(session.bookDir());
        out += ",\"title\":" + capi_json::quote(book->record.title);
        out += ",\"author\":" + capi_json::quote(book->record.author);
        out += ",\"hasText\":" + std::string(capi_json::boolean(session.hasText()));
        out += ",\"hasAudio\":" + std::string(capi_json::boolean(book->playback != nullptr));
        out += ",\"duration\":" + capi_json::number(session.audioDuration());
        out += ",\"audioPosition\":" + capi_json::number(session.loadAudioPosition());
        const auto textPosition = session.loadTextPosition();
        out += ",\"textPosition\":";
        out += textPosition ? positionJson(*textPosition) : "null";
        const auto document = session.document();
        out += ",\"document\":";
        out += document ? documentJson(*document) : "null";
        out += ",\"anchorCount\":" + std::to_string(session.sync().anchors().count());
        out += ",\"language\":" + capi_json::quote(session.loadLanguage());
        out += ",\"languageSource\":" + capi_json::quote(session.loadLanguageSource());
        out += "}";
        return copyString(out);
    });
}

char* reader_book_detect_language_json(ReaderBook* book) {
    return guard("reader_book_detect_language_json", [&]() -> char* {
        if (book == nullptr || !book->session) {
            throw std::runtime_error("book is null");
        }
        if (book->engine == nullptr || book->engine->modelPath.empty()) {
            throw std::runtime_error("sync model path is not configured");
        }
        auto* audio = book->session->audio();
        if (audio == nullptr) {
            throw std::runtime_error("audio metadata is not prepared");
        }
        const LanguageDetectionResult detection =
            detectBookLanguage(*audio, book->engine->modelPath);
        if (detection.determined && !detection.language.empty()) {
            book->session->saveLanguage(detection.language, "detected");
            if (book->engine->orchestrator != nullptr) {
                book->engine->orchestrator->refreshBook(book->session->bookDir());
            }
        }
        std::string out = "{";
        out += "\"language\":" + capi_json::quote(detection.language);
        out += ",\"determined\":" + std::string(capi_json::boolean(detection.determined));
        out += ",\"agreement\":" + capi_json::number(detection.agreement);
        out += ",\"samplesAnalyzed\":" + std::to_string(detection.samplesAnalyzed);
        out += ",\"languageSource\":";
        out += capi_json::quote(book->session->loadLanguageSource());
        out += "}";
        return copyString(out);
    });
}

int reader_book_set_language(ReaderBook* book, const char* language) {
    return guard("reader_book_set_language", [&]() -> int {
        if (book == nullptr || !book->session) {
            throw std::runtime_error("book is null");
        }
        const std::string normalized = normalizeLanguageCode(safe(language));
        if (normalized.empty()) {
            book->session->saveLanguage("", "");
        } else {
            book->session->saveLanguage(normalized, "manual");
        }
        if (book->engine != nullptr && book->engine->orchestrator != nullptr) {
            book->engine->orchestrator->refreshBook(book->session->bookDir());
        }
        return 1;
    });
}

char* reader_book_import_text_file_json(ReaderBook* book, const char* path, const char* format) {
    return guard("reader_book_import_text_file_json", [&]() -> char* {
        if (book == nullptr || !book->session) {
            throw std::runtime_error("book is null");
        }
        const auto result = book->session->importTextFile(safe(path), safe(format));
        return copyString(importResultJson(result));
    });
}

char* reader_book_import_text_json(ReaderBook* book, const char* text, const char* format,
                                   const char* source_name) {
    return guard("reader_book_import_text_json", [&]() -> char* {
        if (book == nullptr || !book->session) {
            throw std::runtime_error("book is null");
        }
        std::string fmt = safe(format);
        if (fmt.empty()) {
            fmt = "txt";
        }
        std::string source = safe(source_name);
        if (source.empty()) {
            source = "<memory>";
        }
        const auto result = book->session->importText(safe(text), fmt, source);
        return copyString(importResultJson(result));
    });
}

char* reader_book_nodes_json(ReaderBook* book, int32_t kind, int32_t offset, int32_t limit) {
    return guard("reader_book_nodes_json", [&]() -> char* {
        if (book == nullptr || !book->session) {
            throw std::runtime_error("book is null");
        }
        auto nodes = book->session->nodes();
        const int32_t start = std::max(0, offset);
        int32_t emitted = 0;
        bool first = true;
        std::string out = "[";
        int32_t index = 0;
        for (const auto& node : nodes) {
            bool include = true;
            if (kind == READER_NODES_ALL) {
                include = true;
            } else if (kind == READER_NODES_BLOCKS) {
                include =
                    node.kind == TextNodeKind::Heading || node.kind == TextNodeKind::Paragraph;
            } else if (kind >= 0) {
                include = static_cast<int>(node.kind) == kind;
            }
            if (!include) {
                continue;
            }
            if (index++ < start) {
                continue;
            }
            if (limit > 0 && emitted >= limit) {
                break;
            }
            if (!first) {
                out += ",";
            }
            first = false;
            out += nodeJson(node);
            ++emitted;
        }
        out += "]";
        return copyString(out);
    });
}

char* reader_book_node_json(ReaderBook* book, int64_t node_id) {
    return guard("reader_book_node_json", [&]() -> char* {
        if (book == nullptr || !book->session) {
            throw std::runtime_error("book is null");
        }
        const auto node = book->session->node(node_id);
        return copyString(node ? nodeJson(*node) : std::string("null"));
    });
}

char* reader_book_search_json(ReaderBook* book, const char* query, int32_t limit, int32_t offset,
                              int32_t prefix_last, int32_t sort_relevance, int32_t snippet_radius) {
    return guard("reader_book_search_json", [&]() -> char* {
        if (book == nullptr || !book->session) {
            throw std::runtime_error("book is null");
        }
        SearchOptions options;
        options.limit = limit < 0 ? 50 : std::min<int32_t>(limit, 500);
        options.offset = std::max(0, offset);
        options.prefixLast = prefix_last != 0;
        options.sort = sort_relevance != 0 ? SearchSort::Relevance : SearchSort::TextOrder;
        if (snippet_radius > 0) {
            options.snippetRadius = static_cast<size_t>(snippet_radius);
        }
        auto& session = *book->session;
        const auto result = session.search(safe(query), options);

        std::string out = "{";
        out += "\"query\":" + capi_json::quote(result.query);
        out += ",\"ftsQuery\":" + capi_json::quote(result.ftsQuery);
        out += ",\"totalMatches\":" + std::to_string(result.totalMatches);
        out += ",\"hasMore\":" + std::string(capi_json::boolean(result.hasMore));
        out += ",\"hits\":[";
        for (std::size_t i = 0; i < result.hits.size(); ++i) {
            const auto& hit = result.hits[i];
            if (i > 0) {
                out += ",";
            }
            const auto node = session.node(hit.nodeId);
            const int64_t parentId = node ? node->parentId : 0;
            size_t parentRelativeStart = hit.nodeDisplayStart;
            size_t parentRelativeEnd = hit.nodeDisplayEnd;
            if (node && node->parentId > 0) {
                const auto parent = session.node(node->parentId);
                if (parent) {
                    parentRelativeStart = hit.displayStart >= parent->displayStart
                                              ? hit.displayStart - parent->displayStart
                                              : 0;
                    parentRelativeEnd = hit.displayEnd >= parent->displayStart
                                            ? hit.displayEnd - parent->displayStart
                                            : 0;
                    parentRelativeEnd = std::min(parentRelativeEnd, parent->displayText.size());
                    parentRelativeStart = std::min(parentRelativeStart, parentRelativeEnd);
                }
            }
            out += "{";
            out += "\"nodeId\":" + std::to_string(hit.nodeId);
            out += ",\"parentId\":" + std::to_string(parentId);
            out += ",\"tokenIndex\":" + std::to_string(hit.tokenIndex);
            out += ",\"globalTokenIndex\":" + std::to_string(hit.globalTokenIndex);
            out += ",\"displayStart\":" + std::to_string(hit.displayStart);
            out += ",\"displayEnd\":" + std::to_string(hit.displayEnd);
            out += ",\"nodeDisplayStart\":" + std::to_string(hit.nodeDisplayStart);
            out += ",\"nodeDisplayEnd\":" + std::to_string(hit.nodeDisplayEnd);
            out += ",\"parentRelativeStart\":" + std::to_string(parentRelativeStart);
            out += ",\"parentRelativeEnd\":" + std::to_string(parentRelativeEnd);
            out += ",\"snippet\":" + capi_json::quote(hit.snippet);
            out += ",\"displayText\":" + capi_json::quote(hit.displayText);
            out += ",\"kind\":" + std::to_string(static_cast<int>(hit.kind));
            out += ",\"kindName\":";
            out += capi_json::quote(capi_json::nodeKindName(static_cast<int>(hit.kind)));
            out += ",\"score\":" + capi_json::number(hit.score);
            out += "}";
        }
        out += "]}";
        return copyString(out);
    });
}

char* reader_book_token_at_offset_json(ReaderBook* book, int64_t display_offset) {
    return guard("reader_book_token_at_offset_json", [&]() -> char* {
        if (book == nullptr || !book->session) {
            throw std::runtime_error("book is null");
        }
        if (display_offset < 0) {
            return copyString("null");
        }
        const auto token = book->session->tokenAtDisplayOffset(static_cast<size_t>(display_offset));
        if (!token) {
            return copyString("null");
        }
        std::string out = "{";
        out += "\"id\":" + std::to_string(token->id);
        out += ",\"nodeId\":" + std::to_string(token->nodeId);
        out += ",\"tokenIndex\":" + std::to_string(token->tokenIndex);
        out += ",\"globalIndex\":" + std::to_string(token->globalIndex);
        out += ",\"text\":" + capi_json::quote(token->text);
        out += ",\"displayStart\":" + std::to_string(token->displayStart);
        out += ",\"displayEnd\":" + std::to_string(token->displayEnd);
        out += "}";
        return copyString(out);
    });
}

double reader_book_text_to_audio(ReaderBook* book, int64_t node_id, int32_t token_index,
                                 int64_t global_token_index, int64_t char_offset,
                                 int32_t include_tentative) {
    return guard("reader_book_text_to_audio", [&]() -> double {
        if (book == nullptr || !book->session) {
            throw std::runtime_error("book is null");
        }
        TextPosition position;
        position.nodeId = node_id;
        position.tokenIndex = token_index;
        position.globalTokenIndex = global_token_index;
        position.charOffset = static_cast<size_t>(std::max<int64_t>(0, char_offset));
        const auto seconds = book->session->textToAudio(position, include_tentative != 0);
        return seconds ? *seconds : std::numeric_limits<double>::quiet_NaN();
    });
}

double reader_book_audio_time_for_text_offset(ReaderBook* book, int64_t display_offset,
                                              int32_t include_tentative) {
    return guard("reader_book_audio_time_for_text_offset", [&]() -> double {
        if (book == nullptr || !book->session) {
            throw std::runtime_error("book is null");
        }
        if (display_offset < 0) {
            return std::numeric_limits<double>::quiet_NaN();
        }
        const auto token = book->session->tokenAtDisplayOffset(static_cast<size_t>(display_offset));
        if (!token) {
            return std::numeric_limits<double>::quiet_NaN();
        }
        TextPosition position;
        position.nodeId = token->nodeId;
        position.tokenIndex = token->tokenIndex;
        position.globalTokenIndex = token->globalIndex;
        position.charOffset = token->displayStart;
        const auto seconds = book->session->textToAudio(position, include_tentative != 0);
        return seconds ? *seconds : std::numeric_limits<double>::quiet_NaN();
    });
}

char* reader_book_sync_progress_json(ReaderBook* book) {
    return guard("reader_book_sync_progress_json", [&]() -> char* {
        if (book == nullptr || !book->session || book->engine == nullptr ||
            book->engine->orchestrator == nullptr) {
            throw std::runtime_error("book is null");
        }
        const SyncProgress progress =
            book->engine->orchestrator->progress(book->session->bookDir());
        return copyString(syncProgressJson(progress));
    });
}

int reader_book_set_focus_text(ReaderBook* book, int64_t node_id, int32_t token_index,
                               int64_t global_token_index, int64_t char_offset) {
    return guard("reader_book_set_focus_text", [&]() -> int {
        if (book == nullptr || !book->session) {
            throw std::runtime_error("book is null");
        }
        TextPosition position;
        position.nodeId = node_id;
        position.tokenIndex = token_index;
        position.globalTokenIndex = global_token_index;
        position.charOffset = static_cast<size_t>(std::max<int64_t>(0, char_offset));
        reportTextFocus(book, position);
        return 1;
    });
}

int reader_book_set_focus_audio(ReaderBook* book, double audio_seconds, int32_t playing,
                                double playback_rate) {
    return guard("reader_book_set_focus_audio", [&]() -> int {
        if (book == nullptr || !book->session) {
            throw std::runtime_error("book is null");
        }
        if (!std::isfinite(audio_seconds)) {
            throw std::runtime_error("invalid audio position");
        }
        if (book->engine == nullptr || book->engine->orchestrator == nullptr ||
            book->engine->modelPath.empty()) {
            return 1;
        }
        Focus focus;
        focus.book = book->session->bookDir();
        focus.mode = ReadingMode::Audio;
        focus.audioSeconds = std::max(0.0, audio_seconds);
        focus.playing = playing != 0;
        focus.playbackRate =
            std::isfinite(playback_rate) && playback_rate > 0.0 ? playback_rate : 1.0;
        book->engine->orchestrator->setFocus(focus);
        return 1;
    });
}

int reader_book_request_sync_at(ReaderBook* book, int64_t node_id, int32_t token_index,
                                int64_t global_token_index, int64_t char_offset) {
    return guard("reader_book_request_sync_at", [&]() -> int {
        if (book == nullptr || !book->session || book->engine == nullptr ||
            book->engine->orchestrator == nullptr) {
            throw std::runtime_error("book is null");
        }
        if (book->engine->modelPath.empty()) {
            throw std::runtime_error("sync model path is not configured");
        }
        TextPosition position;
        position.nodeId = node_id;
        position.tokenIndex = token_index;
        position.globalTokenIndex = global_token_index;
        position.charOffset = static_cast<size_t>(std::max<int64_t>(0, char_offset));
        book->engine->orchestrator->requestSyncAt(book->session->bookDir(), position);
        return 1;
    });
}

int reader_book_request_sync_around_audio(ReaderBook* book, double audio_seconds) {
    return guard("reader_book_request_sync_around_audio", [&]() -> int {
        if (book == nullptr || !book->session || book->engine == nullptr ||
            book->engine->orchestrator == nullptr) {
            throw std::runtime_error("book is null");
        }
        if (book->engine->modelPath.empty()) {
            throw std::runtime_error("sync model path is not configured");
        }
        if (!std::isfinite(audio_seconds)) {
            throw std::runtime_error("invalid audio position");
        }
        book->engine->orchestrator->requestSyncAroundAudio(book->session->bookDir(),
                                                           std::max(0.0, audio_seconds));
        return 1;
    });
}

uint64_t reader_book_request_sync_range(ReaderBook* book, double start_seconds, double end_seconds,
                                        int32_t priority) {
    (void)priority;
    return guard("reader_book_request_sync_range", [&]() -> uint64_t {
        if (book == nullptr || !book->session || book->engine == nullptr ||
            book->engine->orchestrator == nullptr) {
            throw std::runtime_error("book is null");
        }
        if (book->engine->modelPath.empty()) {
            throw std::runtime_error("sync model path is not configured");
        }
        if (!std::isfinite(start_seconds) || !std::isfinite(end_seconds)) {
            throw std::runtime_error("invalid audio range");
        }
        const double center =
            end_seconds > start_seconds ? (start_seconds + end_seconds) * 0.5 : start_seconds;
        book->engine->orchestrator->requestSyncAroundAudio(book->session->bookDir(),
                                                           std::max(0.0, center));
        return 1;
    });
}

uint64_t reader_book_request_sync_around(ReaderBook* book, double center_seconds,
                                         int32_t chunks_behind, int32_t chunks_ahead,
                                         int32_t priority) {
    (void)chunks_behind;
    (void)chunks_ahead;
    (void)priority;
    return guard("reader_book_request_sync_around", [&]() -> uint64_t {
        if (book == nullptr || !book->session || book->engine == nullptr ||
            book->engine->orchestrator == nullptr) {
            throw std::runtime_error("book is null");
        }
        if (book->engine->modelPath.empty()) {
            throw std::runtime_error("sync model path is not configured");
        }
        if (!std::isfinite(center_seconds)) {
            throw std::runtime_error("invalid audio position");
        }
        book->engine->orchestrator->requestSyncAroundAudio(book->session->bookDir(),
                                                           std::max(0.0, center_seconds));
        return 1;
    });
}

uint64_t reader_book_cancel_sync(ReaderBook* book) {
    return guard("reader_book_cancel_sync", [&]() -> uint64_t {
        if (book == nullptr || !book->session || book->engine == nullptr ||
            book->engine->orchestrator == nullptr) {
            throw std::runtime_error("book is null");
        }
        return book->engine->orchestrator->cancelBook(book->session->bookDir());
    });
}

char* reader_book_sync_snapshot_json(ReaderBook* book, double audio_seconds,
                                     int32_t include_tentative) {
    return guard("reader_book_sync_snapshot_json", [&]() -> char* {
        if (book == nullptr || !book->session) {
            throw std::runtime_error("book is null");
        }
        auto& session = *book->session;
        const bool include = include_tentative != 0;
        const auto position = session.audioToText(audio_seconds, include);

        std::string out = "{";
        out += "\"audioSeconds\":" + capi_json::number(audio_seconds);
        out += ",\"position\":";
        out += position ? positionJson(*position) : "null";
        out += ",\"sentence\":";
        if (position) {
            out += sentenceSnapshotJson(session, *position);
        } else {
            out += "null";
        }
        out += ",\"anchorCount\":" + std::to_string(session.sync().anchors().count());
        out += ",\"duration\":" + capi_json::number(session.audioDuration());
        out += ",\"hasAudio\":" + std::string(capi_json::boolean(book->playback != nullptr));
        out += "}";
        return copyString(out);
    });
}

char* reader_book_sync_map_json(ReaderBook* book, int32_t include_tentative) {
    return guard("reader_book_sync_map_json", [&]() -> char* {
        if (book == nullptr || !book->session) {
            throw std::runtime_error("book is null");
        }
        const auto map = book->session->syncMap(include_tentative != 0);
        const auto& anchors = map.anchors();
        std::string out = "[";
        for (std::size_t i = 0; i < anchors.size(); ++i) {
            const auto& anchor = anchors[i];
            if (i > 0) {
                out += ",";
            }
            out += "{";
            out += "\"audioSeconds\":" + capi_json::number(anchor.audioSeconds);
            out += ",\"nodeId\":" + std::to_string(anchor.nodeId);
            out += ",\"tokenIndex\":" + std::to_string(anchor.tokenIndex);
            out += ",\"globalTokenIndex\":" + std::to_string(anchor.globalTokenIndex);
            out += ",\"charOffset\":" + std::to_string(anchor.charOffset);
            out += ",\"confidence\":" + capi_json::number(anchor.confidence);
            out += ",\"status\":";
            out += capi_json::quote(capi_json::anchorStatusName(static_cast<int>(anchor.status)));
            out += "}";
        }
        out += "]";
        return copyString(out);
    });
}

char* reader_book_coverage_json(ReaderBook* book) {
    return guard("reader_book_coverage_json", [&]() -> char* {
        if (book == nullptr || !book->session) {
            throw std::runtime_error("book is null");
        }
        const auto ranges = book->session->sync().coverage().ranges();
        std::string out = "[";
        for (std::size_t i = 0; i < ranges.size(); ++i) {
            const auto& range = ranges[i];
            if (i > 0) {
                out += ",";
            }
            out += "{";
            out += "\"startSeconds\":" + capi_json::number(range.startSeconds);
            out += ",\"endSeconds\":" + capi_json::number(range.endSeconds);
            out += ",\"status\":";
            out += capi_json::quote(capi_json::coverageStatusName(static_cast<int>(range.status)));
            out += ",\"retryCount\":" + std::to_string(range.retryCount);
            out += ",\"error\":" + capi_json::quote(range.error);
            out += "}";
        }
        out += "]";
        return copyString(out);
    });
}

int reader_book_play(ReaderBook* book) {
    return guard("reader_book_play", [&]() -> int {
        if (book == nullptr) {
            throw std::runtime_error("book is null");
        }
        if (!book->playback) {
            throw std::runtime_error("no audio available for this book");
        }
        book->playback->play();
        reportAudioFocus(book, book->playback->position());
        return 1;
    });
}

int reader_book_pause(ReaderBook* book) {
    return guard("reader_book_pause", [&]() -> int {
        if (book == nullptr) {
            throw std::runtime_error("book is null");
        }
        if (!book->playback) {
            throw std::runtime_error("no audio available for this book");
        }
        book->playback->pause();
        reportAudioFocus(book, book->playback->position());
        return 1;
    });
}

int reader_book_toggle_play_pause(ReaderBook* book) {
    return guard("reader_book_toggle_play_pause", [&]() -> int {
        if (book == nullptr) {
            throw std::runtime_error("book is null");
        }
        if (!book->playback) {
            throw std::runtime_error("no audio available for this book");
        }
        book->playback->togglePlayPause();
        reportAudioFocus(book, book->playback->position());
        return 1;
    });
}

int reader_book_stop(ReaderBook* book) {
    return guard("reader_book_stop", [&]() -> int {
        if (book == nullptr) {
            throw std::runtime_error("book is null");
        }
        if (!book->playback) {
            throw std::runtime_error("no audio available for this book");
        }
        book->playback->stop();
        reportAudioFocus(book, book->playback->position());
        return 1;
    });
}

int reader_book_seek(ReaderBook* book, double seconds) {
    return guard("reader_book_seek", [&]() -> int {
        if (book == nullptr) {
            throw std::runtime_error("book is null");
        }
        if (!book->playback) {
            throw std::runtime_error("no audio available for this book");
        }
        book->playback->seekTo(seconds);
        reportAudioFocus(book, book->playback->position());
        return 1;
    });
}

char* reader_book_playback_json(ReaderBook* book) {
    return guard("reader_book_playback_json", [&]() -> char* {
        if (book == nullptr || !book->session) {
            throw std::runtime_error("book is null");
        }
        std::string out = "{";
        if (book->playback) {
            out += "\"state\":";
            out += capi_json::quote(playbackStateName(book->playback->state()));
            out += ",\"position\":" + capi_json::number(book->playback->position());
            out += ",\"duration\":" + capi_json::number(book->playback->duration());
            out += ",\"hasAudio\":true";
        } else {
            out += "\"state\":\"stopped\",\"position\":0,\"duration\":";
            out += capi_json::number(book->session->audioDuration());
            out += ",\"hasAudio\":false";
        }
        out += "}";
        return copyString(out);
    });
}

int reader_book_save_text_position(ReaderBook* book, int64_t node_id, int32_t token_index,
                                   int64_t global_token_index, int64_t char_offset) {
    return guard("reader_book_save_text_position", [&]() -> int {
        if (book == nullptr || !book->session) {
            throw std::runtime_error("book is null");
        }
        TextPosition position;
        position.nodeId = node_id;
        position.tokenIndex = token_index;
        position.globalTokenIndex = global_token_index;
        position.charOffset = static_cast<size_t>(std::max<int64_t>(0, char_offset));
        book->session->saveTextPosition(position);
        reportTextFocus(book, position);
        return 1;
    });
}

char* reader_book_load_text_position_json(ReaderBook* book) {
    return guard("reader_book_load_text_position_json", [&]() -> char* {
        if (book == nullptr || !book->session) {
            throw std::runtime_error("book is null");
        }
        const auto position = book->session->loadTextPosition();
        return copyString(position ? positionJson(*position) : std::string("null"));
    });
}

int reader_book_save_audio_position(ReaderBook* book, double seconds) {
    return guard("reader_book_save_audio_position", [&]() -> int {
        if (book == nullptr || !book->session) {
            throw std::runtime_error("book is null");
        }
        if (!std::isfinite(seconds)) {
            throw std::runtime_error("invalid audio position");
        }
        book->session->saveAudioPosition(std::max(0.0, seconds));
        reportAudioFocus(book, std::max(0.0, seconds));
        return 1;
    });
}

double reader_book_load_audio_position(ReaderBook* book) {
    return guard("reader_book_load_audio_position", [&]() -> double {
        if (book == nullptr || !book->session) {
            throw std::runtime_error("book is null");
        }
        return book->session->loadAudioPosition();
    });
}

} // extern "C"
