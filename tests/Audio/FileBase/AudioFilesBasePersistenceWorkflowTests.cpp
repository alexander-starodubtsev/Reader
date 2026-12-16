#include "Audio/fixtures/AudioTestFixture.hpp"
#include "reader/Audio/AudioFilesBase.hpp"
#include "reader/Audio/Decoder.hpp"

#include <gtest/gtest.h>

#include <cmath>

// Exercises the exact sequence used by the playback/transcription pipeline:
// open -> decode -> save position -> restart -> load position -> seek -> decode.
// Each step is already tested in isolation; this test verifies the whole
// loop remains consistent across process boundaries.

class AudioFilesBasePersistenceWorkflowTests : public AudioTestFixture {};

TEST_F(AudioFilesBasePersistenceWorkflowTests, SaveDecodeRestartResumeDecode) {
    createAudio("chapter.wav", 2.0);

    double savedPosition = 0.0;
    {
        AudioFilesBase af(tempDir.string());
        af.prepare();
        ASSERT_EQ(af.fileCount(), 1);

        Decoder decoder(af);
        auto firstChunk = decoder.decodeNext(0.7);
        ASSERT_FALSE(firstChunk.empty());
        ASSERT_NEAR(decoder.getPosition(), 0.7, 0.05);

        savedPosition = decoder.getPosition();
        af.savePosition(AudioFilesBase::kKeyListen, savedPosition);
    }

    // Simulated process restart: fresh AudioFilesBase over the same directory.
    AudioFilesBase af2(tempDir.string());
    af2.prepare();
    ASSERT_EQ(af2.fileCount(), 1);

    const double restored = af2.loadPosition(AudioFilesBase::kKeyListen);
    EXPECT_NEAR(restored, savedPosition, 1e-3);

    Decoder decoder2(af2);
    decoder2.seekTo(restored, /*exact=*/true);
    ASSERT_NEAR(decoder2.getPosition(), savedPosition, 0.05);

    auto resumed = decoder2.decodeNext(0.5);
    EXPECT_FALSE(resumed.empty());
    EXPECT_NEAR(decoder2.getPosition(), savedPosition + 0.5, 0.05);
}

TEST_F(AudioFilesBasePersistenceWorkflowTests, RefreshDoesNotLoseSavedPosition) {
    // A refresh triggered by a background scan must not clear the playback
    // position, even when the book's file set changes in unrelated ways.
    createAudio("chapter1.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();
    af.savePosition(AudioFilesBase::kKeyListen, 0.42);

    createAudio("chapter2.wav", 1.0);
    ASSERT_TRUE(af.refresh());

    EXPECT_NEAR(af.loadPosition(AudioFilesBase::kKeyListen), 0.42, 1e-6);
}
