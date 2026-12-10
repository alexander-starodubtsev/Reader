#include "Audio/fixtures/AudioTestFixture.hpp"
#include "reader/Audio/AudioFilesBase.hpp"

#include <gtest/gtest.h>

#include <stdexcept>

// All tests use 1-second files so the boundaries are predictable.
class AudioFilesBaseLocateByTimeTests : public AudioTestFixture {};

TEST_F(AudioFilesBaseLocateByTimeTests, WithoutPrepareThrows) {
    AudioFilesBase af(tempDir.string());
    EXPECT_THROW(af.locateByTime(0.0), std::runtime_error);
}

TEST_F(AudioFilesBaseLocateByTimeTests, EmptyBookReturnsSentinel) {
    AudioFilesBase af(tempDir.string());
    af.prepare();
    const auto [idx, off] = af.locateByTime(0.0);
    EXPECT_EQ(idx, -1);
    EXPECT_DOUBLE_EQ(off, 0.0);
}

TEST_F(AudioFilesBaseLocateByTimeTests, NegativeTimeClampsToFirstFile) {
    createAudio("a.wav", 1.0);
    createAudio("b.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();

    const auto [idx, off] = af.locateByTime(-1.0);
    EXPECT_EQ(idx, 0);
    EXPECT_DOUBLE_EQ(off, 0.0);
}

TEST_F(AudioFilesBaseLocateByTimeTests, ZeroTimeIsFirstFile) {
    createAudio("a.wav", 1.0);
    createAudio("b.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();

    const auto [idx, off] = af.locateByTime(0.0);
    EXPECT_EQ(idx, 0);
    EXPECT_DOUBLE_EQ(off, 0.0);
}

TEST_F(AudioFilesBaseLocateByTimeTests, TimeWithinFirstFile) {
    createAudio("a.wav", 1.0);
    createAudio("b.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();

    const auto [idx, off] = af.locateByTime(0.5);
    EXPECT_EQ(idx, 0);
    EXPECT_NEAR(off, 0.5, 0.02);
}

TEST_F(AudioFilesBaseLocateByTimeTests, TimeWithinSecondFile) {
    createAudio("a.wav", 1.0);
    createAudio("b.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();

    const auto [idx, off] = af.locateByTime(1.5);
    EXPECT_EQ(idx, 1);
    EXPECT_NEAR(off, 0.5, 0.05);
}

TEST_F(AudioFilesBaseLocateByTimeTests, TimeJustPastBoundary) {
    // The strict `<` in `absSeconds < acc + r.second` means the exact
    // boundary value falls into the next file with a zero offset. Test a
    // slightly-past-boundary value to be robust against floating-point
    // representation of the boundary itself.
    createAudio("a.wav", 1.0);
    createAudio("b.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();

    const auto [idx, off] = af.locateByTime(1.001);
    EXPECT_EQ(idx, 1);
    EXPECT_NEAR(off, 0.001, 0.02);
}

TEST_F(AudioFilesBaseLocateByTimeTests, TimeAtExactTotalDuration) {
    // absSeconds >= total returns (lastIdx, lastFileDuration), not
    // (lastIdx, 0.0). This is the documented clamping behavior.
    createAudio("a.wav", 1.0);
    createAudio("b.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();

    const auto [idx, off] = af.locateByTime(af.totalSeconds());
    EXPECT_EQ(idx, 1);
    EXPECT_NEAR(off, 1.0, 0.05);
}

TEST_F(AudioFilesBaseLocateByTimeTests, TimeBeyondTotalClampsToLastFile) {
    createAudio("a.wav", 1.0);
    createAudio("b.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();

    const auto [idx, off] = af.locateByTime(999.0);
    EXPECT_EQ(idx, 1);
    EXPECT_NEAR(off, 1.0, 0.05);
}

TEST_F(AudioFilesBaseLocateByTimeTests, SingleFileBeforeDuration) {
    createAudio("only.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();

    const auto [idx, off] = af.locateByTime(0.5);
    EXPECT_EQ(idx, 0);
    EXPECT_NEAR(off, 0.5, 0.02);
}

TEST_F(AudioFilesBaseLocateByTimeTests, SingleFileAtOrAfterDuration) {
    createAudio("only.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();

    const auto [idx, off] = af.locateByTime(2.0);
    EXPECT_EQ(idx, 0);
    EXPECT_NEAR(off, 1.0, 0.05);
}

TEST_F(AudioFilesBaseLocateByTimeTests, ExactBoundaryGoesToNextFile) {
    // The loop uses a strict `<`, so absSeconds == boundary falls through to
    // the next iteration with acc equal to the boundary and produces
    // (nextIdx, 0.0). This pins down the floating-point boundary semantics
    // against a future `<` -> `<=` refactor.
    createAudio("a.wav", 1.0);
    createAudio("b.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();

    const double boundary = af.absoluteStartTime(1);
    const auto [idx, off] = af.locateByTime(boundary);

    EXPECT_EQ(idx, 1);
    EXPECT_NEAR(off, 0.0, 0.02);
}

TEST_F(AudioFilesBaseLocateByTimeTests, NaNReturnsLastFile) {
    // NaN <= 0.0 is false; NaN >= total is false; the loop's
    // `absSeconds < acc + dur` is also false for every file, so the
    // fall-through at the bottom returns the last file's full offset.
    // This is not "correct" but it is the current behavior and it is
    // deterministic. If the API later adds explicit validation, update
    // this test accordingly.
    createAudio("a.wav", 1.0);
    createAudio("b.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();

    const auto [idx, off] = af.locateByTime(std::numeric_limits<double>::quiet_NaN());
    EXPECT_EQ(idx, 1);
    EXPECT_NEAR(off, 1.0, 0.05);
}

TEST_F(AudioFilesBaseLocateByTimeTests, PositiveInfinityClampsToLastFile) {
    createAudio("a.wav", 1.0);
    createAudio("b.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();

    const auto [idx, off] = af.locateByTime(std::numeric_limits<double>::infinity());
    EXPECT_EQ(idx, 1);
    EXPECT_NEAR(off, 1.0, 0.05);
}

TEST_F(AudioFilesBaseLocateByTimeTests, NegativeInfinityClampsToFirstFile) {
    createAudio("a.wav", 1.0);
    createAudio("b.wav", 1.0);
    AudioFilesBase af(tempDir.string());
    af.prepare();

    const auto [idx, off] = af.locateByTime(-std::numeric_limits<double>::infinity());
    EXPECT_EQ(idx, 0);
    EXPECT_DOUBLE_EQ(off, 0.0);
}
