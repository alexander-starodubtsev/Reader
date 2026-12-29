#include "Audio/fixtures/AudioTestFixture.hpp"
#include "reader/Audio/AudioFilesBase.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <filesystem>

// Verifies that the values stored by probeAudio() in the database actually
// describe the file that was generated. No test in the existing suite
// checks that FileInfo.duration / sampleRate / channels / codec / size /
// mtime match the input.

class AudioFilesBaseFieldVerificationTests : public AudioTestFixture {};

TEST_F(AudioFilesBaseFieldVerificationTests, DurationMatchesGenerationParameter) {
    createAudio("chapter.wav", 2.5);
    AudioFilesBase af(tempDir.string());
    af.prepare();

    EXPECT_NEAR(af.getFile(0).duration, 2.5, 0.05);
}

TEST_F(AudioFilesBaseFieldVerificationTests, SampleRateMatchesGenerationParameter) {
    createAudio("chapter.wav", 1.0, /*sampleRate=*/48000);
    AudioFilesBase af(tempDir.string());
    af.prepare();

    EXPECT_EQ(af.getFile(0).sampleRate, 48000);
}

TEST_F(AudioFilesBaseFieldVerificationTests, ChannelsMatchGenerationParameter) {
    createAudio("stereo.wav", 1.0, 44100, /*channels=*/2);
    AudioFilesBase af(tempDir.string());
    af.prepare();

    EXPECT_EQ(af.getFile(0).channels, 2);
}

TEST_F(AudioFilesBaseFieldVerificationTests, MonoSourceReportsOneChannel) {
    createAudio("mono.wav", 1.0, 44100, /*channels=*/1);
    AudioFilesBase af(tempDir.string());
    af.prepare();

    EXPECT_EQ(af.getFile(0).channels, 1);
}

TEST_F(AudioFilesBaseFieldVerificationTests, CodecIsPcmForWavSource) {
    createAudio("chapter.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();

    // The generator produces plain PCM WAV; FFmpeg reports this as
    // "pcm_s16le" (or a close variant). Assert only that the field is
    // populated and lives in the pcm family.
    const auto& codec = af.getFile(0).codec;
    ASSERT_FALSE(codec.empty());
    EXPECT_EQ(codec.compare(0, 4, "pcm_"), 0) << "codec = " << codec;
}

TEST_F(AudioFilesBaseFieldVerificationTests, SizeMatchesFileSizeOnDisk) {
    createAudio("chapter.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();

    const auto onDisk = static_cast<int64_t>(std::filesystem::file_size(tempDir / "chapter.wav"));
    EXPECT_EQ(af.getFile(0).size, onDisk);
}

TEST_F(AudioFilesBaseFieldVerificationTests, MtimeIsNearCurrentTime) {
    createAudio("chapter.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();

    const auto nowSec = std::chrono::duration_cast<std::chrono::seconds>(
                            std::chrono::system_clock::now().time_since_epoch())
                            .count();
    const auto mtime = af.getFile(0).mtime;

    EXPECT_GT(mtime, nowSec - 3600);
    EXPECT_LT(mtime, nowSec + 3600);
}

TEST_F(AudioFilesBaseFieldVerificationTests, BitrateIsNonNegative) {
    createAudio("chapter.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();

    EXPECT_GE(af.getFile(0).bitrate, 0);
}

TEST_F(AudioFilesBaseFieldVerificationTests, TitleIsEmptyForUntaggedWav) {
    // The generator does not embed metadata tags, so the title read from
    // the container must be the default empty string.
    createAudio("chapter.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();

    EXPECT_EQ(af.getFile(0).title, "");
}
