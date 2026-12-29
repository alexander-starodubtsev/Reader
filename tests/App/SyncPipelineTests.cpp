#include "Audio/fixtures/AudioGenerator.hpp"
#include "Common/BookStoreTestFixture.hpp"

#include "reader/App/BookSession.hpp"
#include "reader/App/JobScheduler.hpp"
#include "reader/App/SyncPipeline.hpp"
#include "reader/App/Transcriber.hpp"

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
    static const char* kNames[] = {"alpha",  "bravo",    "charlie", "delta",  "echo",    "foxtrot",
                                   "golf",   "hotel",    "india",   "juliet", "kilo",    "lima",
                                   "mike",   "november", "oscar",   "papa",   "quebec",  "romeo",
                                   "sierra", "tango",    "uniform", "victor", "whiskey", "xray",
                                   "yankee", "zulu",     "amber",   "bronze", "copper",  "diamond"};
    std::vector<std::string> out;
    for (int i = 0; i < count; ++i) {
        if (i < static_cast<int>(sizeof(kNames) / sizeof(kNames[0]))) {
            out.emplace_back(kNames[i]);
        } else {
            out.emplace_back("word" + std::to_string(i));
        }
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

struct FakeTranscriptionState {
    mutable std::mutex mutex;
    std::condition_variable cv;
    std::vector<double> callStarts;
    std::vector<double> createdAt;
    double failStart = -1.0;
    double blockStart = -1.0;
    bool blockEntered = false;
    bool releaseBlock = false;
    std::function<TranscriptResult(double)> responder;
};

class FakeTranscriber final : public Transcriber {
  public:
    FakeTranscriber(std::shared_ptr<FakeTranscriptionState> state, double createdAt)
        : state_(std::move(state)), createdAt_(createdAt) {}

    void setLanguage(const std::string& /*language*/) override {}

    TranscriptResult transcribe(const std::vector<float>& samples,
                                double chunkStartSeconds) override {
        (void)samples;
        std::unique_lock<std::mutex> lock(state_->mutex);
        state_->callStarts.push_back(chunkStartSeconds);
        state_->createdAt.push_back(createdAt_);
        if (std::fabs(chunkStartSeconds - state_->blockStart) < 1e-6) {
            state_->blockEntered = true;
            state_->cv.notify_all();
            state_->cv.wait(lock, [&] { return state_->releaseBlock; });
        }
        if (std::fabs(chunkStartSeconds - state_->failStart) < 1e-6) {
            throw std::runtime_error("fake transcription failure");
        }
        auto responder = state_->responder;
        lock.unlock();
        return responder ? responder(chunkStartSeconds) : TranscriptResult{};
    }

  private:
    std::shared_ptr<FakeTranscriptionState> state_;
    double createdAt_;
};

SyncPipeline::Config makeConfig() {
    SyncPipeline::Config config;
    config.modelVersion = "fake";
    config.language = "en";
    config.chunkSeconds = 3.0;
    config.alignment.nominalAnchorSeconds = 0.5;
    config.maxTranscribers = 1;
    return config;
}

} // namespace

class SyncPipelineTest : public BookStoreTestFixture {
  protected:
    fs::path bookDir;
    std::vector<std::string> words;

    void SetUp() override {
        BookStoreTestFixture::SetUp();
        bookDir = tempDir / "book";
        fs::create_directories(bookDir);
        words = wordList(20);

        AudioTest::generateWav(bookDir / "audio.wav", 6.0, 16000, 1, 440.0);

        session = std::make_unique<BookSession>(bookDir.string());
        session->prepare(true);
        const auto imported = session->importText(joinWords(words, 0, 20), "txt", "book.txt");
        ASSERT_TRUE(imported.imported);
    }

    void TearDown() override {
        session.reset();
        BookStoreTestFixture::TearDown();
    }

    std::shared_ptr<FakeTranscriptionState> makeState() {
        auto state = std::make_shared<FakeTranscriptionState>();
        state->responder = [this](double start) {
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

    static TranscriberPool::Factory factory(const std::shared_ptr<FakeTranscriptionState>& state) {
        return [state] {
            std::lock_guard<std::mutex> lock(state->mutex);
            const double index = static_cast<double>(state->createdAt.size() + 1);
            return std::make_unique<FakeTranscriber>(state, index);
        };
    }

    std::unique_ptr<BookSession> session;
};

TEST_F(SyncPipelineTest, BuildsAnchorsAndSkipsCoveredWork) {
    JobScheduler scheduler(1);
    auto state = makeState();

    {
        SyncPipeline pipeline(scheduler, *session, makeConfig(), factory(state));
        EXPECT_EQ(pipeline.bookId(), session->bookDir());
        EXPECT_EQ(pipeline.lastChunkIndex(), 1);
        EXPECT_NEAR(pipeline.audioDuration(), 6.0, 0.05);
        EXPECT_DOUBLE_EQ(pipeline.chunkBounds(0).first, 0.0);
        EXPECT_DOUBLE_EQ(pipeline.chunkBounds(0).second, 3.0);
        EXPECT_DOUBLE_EQ(pipeline.chunkBounds(1).first, 3.0);
        EXPECT_DOUBLE_EQ(pipeline.chunkBounds(1).second, 6.0);
        EXPECT_NE(pipeline.chunkContentHash(0), pipeline.chunkContentHash(1));

        const JobId id = pipeline.requestRange(0.0, 6.0, JobPriority::P0UserImmediate);
        ASSERT_GT(id, 0);
        scheduler.waitIdle();

        {
            std::lock_guard<std::mutex> lock(state->mutex);
            ASSERT_EQ(state->callStarts.size(), 2U);
            EXPECT_DOUBLE_EQ(state->callStarts[0], 0.0);
            EXPECT_DOUBLE_EQ(state->callStarts[1], 3.0);
        }

        const auto anchors = session->sync().anchors().anchors();
        ASSERT_EQ(anchors.size(), 2U);
        EXPECT_GE(anchors[0].globalTokenIndex, 0);
        EXPECT_LE(anchors[0].globalTokenIndex, 5);
        EXPECT_EQ(anchors[1].globalTokenIndex, 8);
        EXPECT_EQ(anchors[0].status, AnchorStatus::Confirmed);
        EXPECT_EQ(anchors[1].status, AnchorStatus::Confirmed);
        EXPECT_EQ(session->syncMap().size(), 2U);
        EXPECT_TRUE(session->sync().coverage().isCovered(0.0, 3.0));
        EXPECT_TRUE(session->sync().coverage().isCovered(3.0, 6.0));

        // Covered chunks are skipped entirely.
        ASSERT_GT(pipeline.requestRange(0.0, 6.0), 0);
        scheduler.waitIdle();
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            EXPECT_EQ(state->callStarts.size(), 2U);
        }

        // Even without coverage, the transcript cache avoids decoding/transcribing again.
        {
            auto lock = session->store().lock();
            session->store().db() << "DELETE FROM coverage;";
            session->store().db() << "DELETE FROM anchors;";
        }
        ASSERT_GT(pipeline.requestRange(0.0, 6.0, JobPriority::P0UserImmediate), 0);
        scheduler.waitIdle();
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            EXPECT_EQ(state->callStarts.size(), 2U);
        }
        EXPECT_EQ(session->sync().anchors().count(), 2);
        EXPECT_TRUE(session->sync().coverage().isCovered(0.0, 3.0));
        EXPECT_TRUE(session->sync().coverage().isCovered(3.0, 6.0));
    }
}

TEST_F(SyncPipelineTest, RecordsFailureAndContinuesWithNextChunk) {
    JobScheduler scheduler(1);
    auto state = makeState();
    state->failStart = 0.0;

    SyncPipeline pipeline(scheduler, *session, makeConfig(), factory(state));
    ASSERT_GT(pipeline.requestRange(0.0, 6.0, JobPriority::P0UserImmediate), 0);
    scheduler.waitIdle();

    {
        std::lock_guard<std::mutex> lock(state->mutex);
        ASSERT_EQ(state->callStarts.size(), 2U);
    }

    bool foundFailed = false;
    bool foundProcessed = false;
    for (const auto& range : session->sync().coverage().ranges()) {
        if (std::fabs(range.startSeconds) < 1e-6 && std::fabs(range.endSeconds - 3.0) < 1e-6) {
            EXPECT_EQ(range.status, CoverageStatus::Failed);
            EXPECT_NE(range.error.find("fake transcription failure"), std::string::npos);
            foundFailed = true;
        }
        if (std::fabs(range.startSeconds - 3.0) < 1e-6 &&
            std::fabs(range.endSeconds - 6.0) < 1e-6) {
            EXPECT_EQ(range.status, CoverageStatus::Processed);
            foundProcessed = true;
        }
    }
    EXPECT_TRUE(foundFailed);
    EXPECT_TRUE(foundProcessed);

    const auto anchors = session->sync().anchors().anchors();
    ASSERT_EQ(anchors.size(), 1U);
    EXPECT_EQ(anchors[0].globalTokenIndex, 8);
}

TEST_F(SyncPipelineTest, CancellationStopsAfterCurrentChunkAndReusesTranscriptCache) {
    JobScheduler scheduler(1);
    auto state = makeState();
    state->blockStart = 0.0;

    SyncPipeline pipeline(scheduler, *session, makeConfig(), factory(state));
    ASSERT_GT(pipeline.requestRange(0.0, 6.0, JobPriority::P0UserImmediate), 0);
    ASSERT_TRUE(waitFor([&] {
        std::lock_guard<std::mutex> lock(state->mutex);
        return state->blockEntered;
    }));

    EXPECT_GE(pipeline.cancelAll(), 1U);
    {
        std::lock_guard<std::mutex> lock(state->mutex);
        state->releaseBlock = true;
    }
    state->cv.notify_all();
    scheduler.waitIdle();

    {
        std::lock_guard<std::mutex> lock(state->mutex);
        ASSERT_EQ(state->callStarts.size(), 1U);
        EXPECT_DOUBLE_EQ(state->callStarts[0], 0.0);
        state->blockStart = -1.0;
    }
    EXPECT_EQ(session->sync().anchors().count(), 0);
    EXPECT_FALSE(session->sync().coverage().isCovered(0.0, 3.0));

    // The first chunk's transcript was cached before cancellation; the retry only
    // transcribes the second chunk and then aligns both.
    ASSERT_GT(pipeline.requestRange(0.0, 6.0, JobPriority::P0UserImmediate), 0);
    scheduler.waitIdle();

    {
        std::lock_guard<std::mutex> lock(state->mutex);
        ASSERT_EQ(state->callStarts.size(), 2U);
        EXPECT_DOUBLE_EQ(state->callStarts[1], 3.0);
    }
    EXPECT_EQ(session->sync().anchors().count(), 2);
    EXPECT_TRUE(session->sync().coverage().isCovered(0.0, 3.0));
    EXPECT_TRUE(session->sync().coverage().isCovered(3.0, 6.0));
}

TEST_F(SyncPipelineTest, RequestAroundCoversNeighboringChunks) {
    JobScheduler scheduler(1);
    auto state = makeState();

    SyncPipeline pipeline(scheduler, *session, makeConfig(), factory(state));
    // Center at 3.0 (chunk 1), ask for one chunk behind/ahead -> chunks 0..1.
    ASSERT_GT(pipeline.requestAround(3.0, 1, 1, JobPriority::P1CurrentNear), 0);
    scheduler.waitIdle();

    {
        std::lock_guard<std::mutex> lock(state->mutex);
        ASSERT_EQ(state->callStarts.size(), 2U);
    }
    EXPECT_EQ(session->sync().anchors().count(), 2);

    // Empty/invalid requests are rejected without creating jobs.
    EXPECT_EQ(pipeline.requestRange(5.0, 5.0), 0U);
    EXPECT_EQ(pipeline.requestRange(-10.0, -1.0), 0U);
    EXPECT_EQ(pipeline.requestRange(std::nan(""), 1.0), 0U);
}
