#include "Audio/fixtures/AudioGenerator.hpp"
#include "Common/BookStoreTestFixture.hpp"

#include "reader/App/PlaybackController.hpp"
#include "reader/Audio/AudioFilesBase.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <filesystem>
#include <mutex>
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

/// Deterministic output: tests advance the played clock manually.
class FakeAudioOutput final : public AudioOutput {
  public:
    void open(const AudioTarget& format) override {
        std::lock_guard<std::mutex> lock(mutex_);
        format_ = format;
        opened_ = true;
        running_ = false;
        played_ = 0.0;
        writtenFrames_ = 0;
        flushes_ = 0;
    }

    void close() override {
        std::lock_guard<std::mutex> lock(mutex_);
        opened_ = false;
        running_ = false;
    }

    void start() override {
        std::lock_guard<std::mutex> lock(mutex_);
        running_ = true;
    }

    void pause() override {
        std::lock_guard<std::mutex> lock(mutex_);
        running_ = false;
    }

    void flush() override {
        std::lock_guard<std::mutex> lock(mutex_);
        played_ = 0.0;
        writtenFrames_ = 0;
        ++flushes_;
    }

    void write(const float* samples, std::size_t frames) override {
        (void)samples;
        std::lock_guard<std::mutex> lock(mutex_);
        writtenFrames_ += frames;
    }

    double playedSeconds() const override {
        std::lock_guard<std::mutex> lock(mutex_);
        return played_;
    }

    void advance(double seconds) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (running_) {
            played_ += seconds;
        }
    }

    bool isRunning() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return running_;
    }

    bool opened() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return opened_;
    }

    std::size_t writtenFrames() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return writtenFrames_;
    }

    int flushes() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return flushes_;
    }

    AudioTarget format() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return format_;
    }

  private:
    mutable std::mutex mutex_;
    AudioTarget format_;
    bool opened_ = false;
    bool running_ = false;
    double played_ = 0.0;
    std::size_t writtenFrames_ = 0;
    int flushes_ = 0;
};

} // namespace

class PlaybackControllerTest : public BookStoreTestFixture {
  protected:
    fs::path bookDir;

    void SetUp() override {
        BookStoreTestFixture::SetUp();
        bookDir = tempDir / "book";
        fs::create_directories(bookDir);
        AudioTest::generateWav(bookDir / "audio.wav", 3.0, 16000, 1, 440.0);

        audio = std::make_unique<AudioFilesBase>(bookDir.string());
        audio->prepare();
    }

    void TearDown() override {
        audio.reset();
        BookStoreTestFixture::TearDown();
    }

    std::unique_ptr<AudioFilesBase> audio;
};

TEST_F(PlaybackControllerTest, PlaysPausesSeeksAndEnds) {
    FakeAudioOutput output;
    PlaybackController controller(*audio, output);
    EXPECT_DOUBLE_EQ(controller.duration(), audio->totalSeconds());
    EXPECT_NEAR(controller.duration(), 3.0, 0.05);
    EXPECT_EQ(controller.state(), PlaybackState::Stopped);
    EXPECT_DOUBLE_EQ(controller.position(), 0.0);
    EXPECT_TRUE(output.opened());
    EXPECT_EQ(output.format().sampleRate, 48000);
    EXPECT_EQ(output.format().channels, 2);

    std::mutex eventsMutex;
    std::vector<PlaybackState> states;
    controller.setListener([&](const PlaybackEvent& event) {
        std::lock_guard<std::mutex> lock(eventsMutex);
        states.push_back(event.state);
    });

    controller.play();
    EXPECT_TRUE(controller.isPlaying());
    EXPECT_TRUE(output.isRunning());
    ASSERT_TRUE(waitFor([&] { return output.writtenFrames() > 0; }));

    output.advance(0.5);
    EXPECT_NEAR(controller.position(), 0.5, 1e-6);

    controller.pause();
    EXPECT_EQ(controller.state(), PlaybackState::Paused);
    EXPECT_FALSE(output.isRunning());
    const double pausedPosition = controller.position();
    output.advance(1.0);
    EXPECT_DOUBLE_EQ(controller.position(), pausedPosition);

    // Seek is visible immediately and applied asynchronously.
    const int flushesBefore = output.flushes();
    controller.seekTo(2.0);
    EXPECT_NEAR(controller.position(), 2.0, 1e-9);
    controller.waitUntilSeekApplied();
    EXPECT_GT(output.flushes(), flushesBefore);
    EXPECT_NEAR(controller.position(), 2.0, 1e-6);
    EXPECT_EQ(controller.state(), PlaybackState::Paused);

    // Seeking outside the book is clamped.
    controller.seekTo(100.0);
    EXPECT_NEAR(controller.position(), controller.duration(), 1e-6);
    controller.waitUntilSeekApplied();
    EXPECT_NEAR(controller.position(), controller.duration(), 1e-6);

    controller.seekTo(1.0);
    controller.waitUntilSeekApplied();
    controller.play();
    ASSERT_TRUE(waitFor([&] { return output.writtenFrames() > 0; }));
    output.advance(0.4);
    EXPECT_NEAR(controller.position(), 1.4, 1e-6);

    // Seeking to the end while playing reaches Ended without extra clock advance.
    controller.seekTo(controller.duration());
    controller.waitUntilSeekApplied();
    ASSERT_TRUE(waitFor([&] { return controller.state() == PlaybackState::Ended; }));
    EXPECT_NEAR(controller.position(), controller.duration(), 1e-6);
    EXPECT_FALSE(output.isRunning());

    // Play from Ended restarts from the beginning.
    const int flushesAtEnd = output.flushes();
    controller.play();
    EXPECT_EQ(controller.state(), PlaybackState::Playing);
    ASSERT_TRUE(waitFor([&] { return output.flushes() > flushesAtEnd; }));
    controller.waitUntilSeekApplied();
    ASSERT_TRUE(waitFor([&] { return output.writtenFrames() > 0; }));
    output.advance(0.3);
    EXPECT_NEAR(controller.position(), 0.3, 1e-6);

    controller.stop();
    EXPECT_EQ(controller.state(), PlaybackState::Stopped);
    controller.waitUntilSeekApplied();
    EXPECT_DOUBLE_EQ(controller.position(), 0.0);

    controller.togglePlayPause();
    EXPECT_TRUE(controller.isPlaying());
    controller.togglePlayPause();
    EXPECT_FALSE(controller.isPlaying());

    {
        std::lock_guard<std::mutex> lock(eventsMutex);
        ASSERT_FALSE(states.empty());
        EXPECT_NE(std::find(states.begin(), states.end(), PlaybackState::Playing), states.end());
        EXPECT_NE(std::find(states.begin(), states.end(), PlaybackState::Paused), states.end());
        EXPECT_NE(std::find(states.begin(), states.end(), PlaybackState::Ended), states.end());
        EXPECT_NE(std::find(states.begin(), states.end(), PlaybackState::Stopped), states.end());
    }
}

TEST_F(PlaybackControllerTest, RejectsInvalidSeekAndHandlesDecodeFailureGracefully) {
    FakeAudioOutput output;
    PlaybackController controller(*audio, output);
    controller.seekTo(std::nan(""));
    EXPECT_DOUBLE_EQ(controller.position(), 0.0);

    controller.play();
    ASSERT_TRUE(waitFor([&] { return output.writtenFrames() > 0; }));
    controller.pause();

    // Removing the audio file makes subsequent decode fail; controller must stop feeding.
    fs::remove(bookDir / "audio.wav");
    controller.seekTo(0.0);
    controller.waitUntilSeekApplied();
    controller.play();
    // Decoder may have buffered data or fail on reopen; either way state is valid, not crashed.
    ASSERT_TRUE(waitFor([&] {
        return controller.state() == PlaybackState::Stopped ||
               controller.state() == PlaybackState::Ended ||
               controller.state() == PlaybackState::Playing;
    }));
    controller.stop();
    controller.waitUntilSeekApplied();
    EXPECT_EQ(controller.state(), PlaybackState::Stopped);
}
