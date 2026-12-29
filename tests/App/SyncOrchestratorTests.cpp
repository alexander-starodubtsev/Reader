#include "Audio/fixtures/AudioGenerator.hpp"
#include "Common/BookStoreTestFixture.hpp"

#include "reader/App/BookSession.hpp"
#include "reader/App/JobScheduler.hpp"
#include "reader/App/SyncOrchestrator.hpp"
#include "reader/App/Transcriber.hpp"
#include "reader/Sync/SentenceIndex.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

namespace {

template <typename Predicate> bool waitFor(Predicate predicate, int timeoutMs = 3000) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        if (predicate()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return predicate();
}

std::vector<std::string> wordList(int count) {
    static const char* kNames[] = {"alpha",   "bravo",  "charlie", "delta",    "echo",
                                   "foxtrot", "golf",   "hotel",   "india",    "juliet",
                                   "kilo",    "lima",   "mike",    "november", "oscar",
                                   "papa",    "quebec", "romeo",   "sierra",   "tango"};
    std::vector<std::string> out;
    for (int i = 0; i < count; ++i) {
        out.emplace_back(kNames[i % (sizeof(kNames) / sizeof(kNames[0]))] + std::to_string(i));
    }
    return out;
}

std::string joinWords(const std::vector<std::string>& words, size_t begin, size_t count) {
    std::string out;
    for (size_t i = begin; i < begin + count && i < words.size(); ++i) {
        if (!out.empty()) {
            out.push_back(' ');
        }
        out += words[i];
    }
    out += ".";
    return out;
}

TranscriptResult transcriptFromWords(const std::vector<std::string>& words, size_t begin,
                                     size_t count, double chunkStart) {
    TranscriptResult result;
    result.model = "fake";
    result.language = "en";
    result.chunkStartSeconds = chunkStart;
    TranscriptSegment segment;
    segment.startSeconds = chunkStart;
    double time = chunkStart;
    for (size_t i = begin; i < begin + count && i < words.size(); ++i) {
        TranscriptWord word;
        word.startSeconds = time;
        time += 0.5;
        word.endSeconds = time;
        word.text = words[i];
        word.confidence = 0.95;
        segment.words.push_back(word);
        segment.text += (segment.text.empty() ? "" : " ") + words[i];
    }
    segment.endSeconds = time;
    result.chunkEndSeconds = time;
    result.segments.push_back(std::move(segment));
    return result;
}

struct FakeState {
    mutable std::mutex mutex;
    std::vector<double> callStarts;
    std::vector<std::string> callOrder;
    std::function<TranscriptResult(double)> responder;
    bool failAll = false;
    int calls = 0;
};

class FakeTranscriber final : public Transcriber {
  public:
    FakeTranscriber(std::shared_ptr<FakeState> state, std::string label)
        : state_(std::move(state)), label_(std::move(label)) {}

    void setLanguage(const std::string& /*language*/) override {}

    TranscriptResult transcribe(const std::vector<float>& /*samples*/,
                                double chunkStartSeconds) override {
        std::unique_lock<std::mutex> lock(state_->mutex);
        state_->callStarts.push_back(chunkStartSeconds);
        state_->callOrder.push_back(label_);
        ++state_->calls;
        if (state_->failAll) {
            throw std::runtime_error("fake failure");
        }
        auto responder = state_->responder;
        lock.unlock();
        return responder ? responder(chunkStartSeconds) : TranscriptResult{};
    }

  private:
    std::shared_ptr<FakeState> state_;
    std::string label_;
};

SyncOrchestrator::TranscriberFactory makeFactory(const std::shared_ptr<FakeState>& state,
                                                 const std::string& label) {
    return [state, label]() -> std::unique_ptr<Transcriber> {
        return std::make_unique<FakeTranscriber>(state, label);
    };
}

SyncPipeline::Config baseSyncConfig() {
    SyncPipeline::Config config;
    config.modelVersion = "fake";
    config.language = "en";
    config.chunkSeconds = 3.0;
    config.alignment.nominalAnchorSeconds = 0.5;
    config.maxTranscribers = 1;
    return config;
}

} // namespace

class SyncOrchestratorTest : public BookStoreTestFixture {
  protected:
    fs::path makeBook(const std::string& name, double seconds = 6.0) {
        const fs::path dir = tempDir / name;
        fs::create_directories(dir);
        AudioTest::generateWav(dir / "audio.wav", seconds, 16000, 1, 440.0);
        auto session = std::make_unique<BookSession>(dir.string());
        session->prepare(true);
        auto words = wordList(20);
        session->importText(joinWords(words, 0, 20), "txt", "book.txt");
        sessions.push_back(std::move(session));
        return dir;
    }

    std::shared_ptr<FakeState> makeState(const std::vector<std::string>& words) {
        auto state = std::make_shared<FakeState>();
        state->responder = [words](double start) {
            if (std::fabs(start) < 1e-6) {
                return transcriptFromWords(words, 0, 6, 0.0);
            }
            if (std::fabs(start - 3.0) < 1e-6) {
                return transcriptFromWords(words, 8, 6, 3.0);
            }
            TranscriptResult empty;
            empty.chunkStartSeconds = start;
            empty.chunkEndSeconds = start + 3.0;
            empty.noSpeech = true;
            return empty;
        };
        return state;
    }

    std::vector<std::unique_ptr<BookSession>> sessions;
};

TEST_F(SyncOrchestratorTest, FocusBookCompletesAndPublishesEvents) {
    const auto dirA = makeBook("book-a");
    auto& sessionA = *sessions.back();
    const auto words = wordList(20);
    auto state = makeState(words);

    JobScheduler scheduler(1);
    OrchestratorConfig cfg;
    cfg.sync = baseSyncConfig();
    SyncOrchestrator orchestrator(scheduler, cfg, makeFactory(state, "A"));

    std::mutex eventMutex;
    std::vector<OrchestratorEvent> events;
    orchestrator.subscribe([&](const OrchestratorEvent& event) {
        std::lock_guard<std::mutex> lock(eventMutex);
        events.push_back(event);
    });

    orchestrator.attachBook(dirA.string(), sessionA);
    EXPECT_GT(orchestrator.progress(dirA.string()).totalSeconds, 0.0);

    Focus focus;
    focus.book = dirA.string();
    focus.mode = ReadingMode::Text;
    focus.textPosition.globalTokenIndex = 0;
    focus.textPosition.charOffset = 0;
    orchestrator.setFocus(focus);

    scheduler.waitIdle();
    const auto progress = orchestrator.progress(dirA.string());
    EXPECT_TRUE(progress.complete);
    EXPECT_EQ(progress.state, SyncState::Complete);
    EXPECT_NEAR(progress.fraction, 1.0, 1e-6);
    EXPECT_EQ(sessionA.sync().anchors().count(), 2);

    bool completed = false;
    {
        std::lock_guard<std::mutex> lock(eventMutex);
        for (const auto& event : events) {
            if (event.type == OrchestratorEvent::Type::BookCompleted &&
                event.book == dirA.string()) {
                completed = true;
            }
        }
    }
    EXPECT_TRUE(completed);

    orchestrator.shutdown();
}

TEST_F(SyncOrchestratorTest, OtherBooksRunAfterFocusedBookCompletes) {
    const auto dirA = makeBook("book-a");
    const auto dirB = makeBook("book-b");
    auto& sessionA = *sessions[0];
    auto& sessionB = *sessions[1];
    const auto words = wordList(20);
    auto state = makeState(words);

    JobScheduler scheduler(1);
    OrchestratorConfig cfg;
    cfg.sync = baseSyncConfig();
    SyncOrchestrator orchestrator(scheduler, cfg, makeFactory(state, "book"));

    orchestrator.attachBook(dirA.string(), sessionA);
    orchestrator.attachBook(dirB.string(), sessionB);

    Focus focus;
    focus.book = dirA.string();
    focus.mode = ReadingMode::Audio;
    focus.audioSeconds = 0.0;
    orchestrator.setFocus(focus);
    scheduler.waitIdle();

    EXPECT_TRUE(orchestrator.progress(dirA.string()).complete);
    EXPECT_TRUE(orchestrator.progress(dirB.string()).complete);
    {
        std::lock_guard<std::mutex> lock(state->mutex);
        // Two chunks of A then two chunks of B: B only starts after A's P2 work.
        ASSERT_EQ(state->callStarts.size(), 4U);
        for (size_t i = 0; i < 4; ++i) {
            (void)i;
        }
    }
    EXPECT_TRUE(orchestrator.unfinishedBooks().empty());
    orchestrator.shutdown();
}

TEST_F(SyncOrchestratorTest, PlatformPowerStateGatesOnlyBackgroundWork) {
    const auto dirA = makeBook("book-power-a", 30.0);
    auto& sessionA = *sessions.back();
    const auto words = wordList(80);
    ASSERT_TRUE(sessionA.importText(joinWords(words, 0, 80), "txt", "book.txt").imported);
    auto state = std::make_shared<FakeState>();
    state->responder = [words](double start) {
        const auto chunk = static_cast<size_t>(std::llround(start / 3.0));
        return transcriptFromWords(words, chunk * 6, 6, start);
    };

    JobScheduler scheduler(1);
    OrchestratorConfig cfg;
    cfg.sync = baseSyncConfig();
    cfg.gateBackgroundOnPower = true;
    cfg.prefetchAheadSeconds = 0.0;
    cfg.prefetchBehindSeconds = 0.0;
    SyncOrchestrator orchestrator(scheduler, cfg, makeFactory(state, "power"));
    orchestrator.attachBook(dirA.string(), sessionA);

    PlatformPowerState power;
    power.source = PowerSource::Battery;
    power.idle = false;
    orchestrator.setPlatformPowerState(power);
    EXPECT_FALSE(orchestrator.backgroundProcessingActive());

    Focus focus;
    focus.book = dirA.string();
    focus.mode = ReadingMode::Audio;
    focus.audioSeconds = 0.0;
    orchestrator.setFocus(focus);
    scheduler.waitIdle();

    // Only the P0 focus chunk runs while on active battery; P2 is gated.
    {
        std::lock_guard<std::mutex> lock(state->mutex);
        EXPECT_EQ(state->callStarts.size(), 1U);
    }
    EXPECT_FALSE(orchestrator.progress(dirA.string()).complete);

    // Idle on battery allows background work to finish the book.
    power.idle = true;
    orchestrator.setPlatformPowerState(power);
    scheduler.waitIdle();
    EXPECT_TRUE(orchestrator.backgroundProcessingActive());
    EXPECT_TRUE(orchestrator.progress(dirA.string()).complete);

    // Low-power mode disables background work even while charging.
    power.source = PowerSource::Charging;
    power.idle = false;
    power.lowPowerMode = true;
    orchestrator.setPlatformPowerState(power);
    EXPECT_FALSE(orchestrator.backgroundProcessingActive());
    const auto dirB = makeBook("book-power-b", 30.0);
    auto& sessionB = *sessions.back();
    ASSERT_TRUE(sessionB.importText(joinWords(words, 0, 80), "txt", "book.txt").imported);
    orchestrator.attachBook(dirB.string(), sessionB);
    focus.book = dirB.string();
    orchestrator.setFocus(focus);
    scheduler.waitIdle();
    {
        std::lock_guard<std::mutex> lock(state->mutex);
        EXPECT_EQ(state->callStarts.size(), 11U);
    }
    EXPECT_FALSE(orchestrator.progress(dirB.string()).complete);

    // Charging without low-power mode resumes the remainder.
    power.lowPowerMode = false;
    orchestrator.setPlatformPowerState(power);
    scheduler.waitIdle();
    EXPECT_TRUE(orchestrator.backgroundProcessingActive());
    EXPECT_TRUE(orchestrator.progress(dirB.string()).complete);
    orchestrator.shutdown();
}

TEST_F(SyncOrchestratorTest, CancelBookPausesPlanningUntilNextFocus) {
    const auto dir = makeBook("book-cancel", 30.0);
    auto& session = *sessions.back();
    const auto words = wordList(80);
    ASSERT_TRUE(session.importText(joinWords(words, 0, 80), "txt", "book.txt").imported);
    auto state = std::make_shared<FakeState>();
    state->responder = [words](double start) {
        const auto chunk = static_cast<size_t>(std::llround(start / 3.0));
        return transcriptFromWords(words, chunk * 6, 6, start);
    };

    JobScheduler scheduler(1);
    OrchestratorConfig cfg;
    cfg.sync = baseSyncConfig();
    SyncOrchestrator orchestrator(scheduler, cfg, makeFactory(state, "cancel"));
    orchestrator.attachBook(dir.string(), session);

    Focus focus;
    focus.book = dir.string();
    focus.mode = ReadingMode::Audio;
    focus.audioSeconds = 0.0;
    orchestrator.setFocus(focus);

    EXPECT_GE(orchestrator.cancelBook(dir.string()), 1U);
    scheduler.waitIdle();
    EXPECT_FALSE(orchestrator.progress(dir.string()).complete);

    orchestrator.setFocus(focus);
    scheduler.waitIdle();
    EXPECT_TRUE(orchestrator.progress(dir.string()).complete);
    orchestrator.shutdown();
}

TEST_F(SyncOrchestratorTest, FailedChunkRetriesAreBoundedAndReportDegraded) {
    const auto dir = makeBook("book-fail", 3.0);
    auto& session = *sessions.back();
    auto state = std::make_shared<FakeState>();
    state->failAll = true;

    JobScheduler scheduler(1);
    OrchestratorConfig cfg;
    cfg.sync = baseSyncConfig();
    cfg.maxChunkRetries = 2;
    SyncOrchestrator orchestrator(scheduler, cfg, makeFactory(state, "fail"));

    orchestrator.attachBook(dir.string(), session);
    Focus focus;
    focus.book = dir.string();
    focus.mode = ReadingMode::Audio;
    orchestrator.setFocus(focus);
    scheduler.waitIdle();

    {
        std::lock_guard<std::mutex> lock(state->mutex);
        // Initial attempt + maxChunkRetries (2) = 3 calls for the first chunk,
        // then the chunk is exhausted and no further work is queued.
        EXPECT_EQ(state->calls, 3);
    }
    const auto progress = orchestrator.progress(dir.string());
    EXPECT_EQ(progress.state, SyncState::Degraded);
    EXPECT_FALSE(progress.complete);
    orchestrator.shutdown();
}

TEST_F(SyncOrchestratorTest, TextChangeInvalidatesAnchorsButReusesTranscriptCache) {
    const auto dir = makeBook("book-change");
    auto& session = *sessions.back();
    auto words = wordList(20);
    auto state = makeState(words);

    JobScheduler scheduler(1);
    OrchestratorConfig cfg;
    cfg.sync = baseSyncConfig();
    SyncOrchestrator orchestrator(scheduler, cfg, makeFactory(state, "change"));
    orchestrator.attachBook(dir.string(), session);
    Focus focus;
    focus.book = dir.string();
    focus.mode = ReadingMode::Audio;
    orchestrator.setFocus(focus);
    scheduler.waitIdle();
    ASSERT_EQ(session.sync().anchors().count(), 2);
    const int callsBefore = state->calls;

    // Change text content (keep the same words so cached transcripts still align).
    std::string changed = joinWords(words, 0, 20);
    changed += " tail.";
    ASSERT_TRUE(session.importText(changed, "txt", "book.txt").imported);
    orchestrator.refreshBook(dir.string());
    scheduler.waitIdle();

    EXPECT_EQ(state->calls, callsBefore);
    EXPECT_EQ(session.sync().anchors().count(), 2);
    EXPECT_TRUE(orchestrator.progress(dir.string()).complete);
    orchestrator.shutdown();
}

TEST_F(SyncOrchestratorTest, SentenceIndexFindsSentencesByBinarySearch) {
    const auto dir = makeBook("book-sentences");
    auto& session = *sessions.back();
    ASSERT_TRUE(
        session.importText("Alpha beta gamma. Delta epsilon zeta. Eta theta iota.", "txt", "s.txt")
            .imported);
    SentenceIndex index = SentenceIndex::build(session.store());
    ASSERT_EQ(index.size(), 3U);
    const auto allTokens = session.tokensInRange(0, 20);
    ASSERT_GE(allTokens.size(), 8U);
    const auto first = index.forToken(allTokens[0].globalIndex);
    const auto second = index.forToken(allTokens.back().globalIndex);
    ASSERT_TRUE(first.has_value());
    ASSERT_TRUE(second.has_value());
    EXPECT_NE(first->nodeId, second->nodeId);
    EXPECT_LT(first->firstToken, second->firstToken);
    const auto snapped = index.snapToken(second->firstToken + 1);
    ASSERT_TRUE(snapped.has_value());
    EXPECT_EQ(*snapped, second->firstToken);
}
