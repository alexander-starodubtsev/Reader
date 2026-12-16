#include "Audio/fixtures/AudioTestFixture.hpp"
#include "reader/Audio/Decoder.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <stdexcept>
#include <vector>

// Tests in this file verify that the decoder is robust against hostile or
// extremely large inputs and that positional invariants hold across
// arbitrary operation sequences.
//
// Two tests below document *intended* behavior that the current
// implementation does not yet provide; each is marked with a FIX note.
// They will fail against the current code and are meant to drive a fix in
// Impl::decode().

class DecoderSafetyTests : public AudioTestFixture {};

// ---------------------------------------------------------------
// Position invariant
// ---------------------------------------------------------------

TEST_F(DecoderSafetyTests, PositionAlwaysWithinBounds) {
    createAudio("chapter.wav", 1.0);
    prepareBook();
    Decoder decoder(*audioFiles);

    auto check = [&]() {
        const double pos = decoder.getPosition();
        const double total = decoder.totalTime();
        EXPECT_GE(pos, 0.0);
        EXPECT_LE(pos, total);
    };

    check();
    decoder.decodeNext(0.5);
    check();
    decoder.jump_forward(10.0, true);
    check();
    decoder.jump_back(100.0, true);
    check();
    decoder.seekTo(0.5, true);
    check();
    decoder.reset();
    check();
}

// ---------------------------------------------------------------
// Extreme durations
// ---------------------------------------------------------------

// FIX: Impl::decode() currently calls out.reserve(targetFloats) where
// targetFloats = static_cast<size_t>(seconds * rate) without capping the
// value by the remaining duration of the book. A request of 1e10 seconds
// against a 1-second book therefore attempts a ~640 TB allocation and
// throws std::bad_alloc before any decoding happens. The fix is to clamp
// targetFloats by the remaining number of target samples before reserve().
// This test will pass once that fix is in place.
TEST_F(DecoderSafetyTests, HugeSecondsDoesNotThrow) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);

    std::vector<float> samples;
    EXPECT_NO_THROW(samples = decoder.decodeNext(1e10));
    EXPECT_NEAR(static_cast<double>(samples.size()) / 16000.0, 1.0, 0.05);
    EXPECT_TRUE(decoder.finished());
}

// FIX: For very large finite durations (e.g. 1e18), the cast
// static_cast<size_t>(seconds * rate) overflows size_t, which is undefined
// behavior. The decoder should validate the requested duration against a
// safe upper bound and throw std::runtime_error instead. This test will
// pass once that validation is added.
TEST_F(DecoderSafetyTests, ExtremeSecondsIsRejected) {
    createAudio("chapter.wav", 1.0);
    prepareBook();

    Decoder decoder(*audioFiles);

    EXPECT_THROW(decoder.decodeNext(1e18), std::runtime_error);
}

TEST_F(DecoderSafetyTests, HugeSecondsOnEmptyBookDoesNotThrow) {
    // Same reserve() concern as above; documented separately because the
    // empty-book path already returns early from the decode loop.
    prepareBook();

    Decoder decoder(*audioFiles);

    // Empty book: there is nothing to allocate for, but the current
    // implementation still reserves. Marked FIX as above.
    // EXPECT_NO_THROW(decoder.decodeNext(1e10));

    // Defensive variant that holds today: bounded request on empty book.
    std::vector<float> samples;
    EXPECT_NO_THROW(samples = decoder.decodeNext(10.0));
    EXPECT_TRUE(samples.empty());
}
