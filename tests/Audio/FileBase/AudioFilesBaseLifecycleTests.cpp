#include "Audio/fixtures/AudioTestFixture.hpp"
#include "reader/Audio/AudioFilesBase.hpp"

#include <gtest/gtest.h>

#include <utility>

class AudioFilesBaseLifecycleTests : public AudioTestFixture {};

// -------- move semantics --------

TEST_F(AudioFilesBaseLifecycleTests, MoveConstructorPreservesPreparedState) {
    createAudio("chapter.wav", 1.0);
    AudioFilesBase original(tempDir.string());
    original.prepare();
    ASSERT_EQ(original.fileCount(), 1);

    AudioFilesBase moved(std::move(original));
    EXPECT_EQ(moved.fileCount(), 1);
    EXPECT_EQ(moved.getFile(0).relPath, "chapter.wav");
}

TEST_F(AudioFilesBaseLifecycleTests, MoveConstructorPreservesMetadata) {
    AudioFilesBase original(tempDir.string());
    original.prepare();
    original.setBookMeta("title", "Moved");
    original.savePosition("listen", 7.5);

    AudioFilesBase moved(std::move(original));
    EXPECT_EQ(moved.bookMeta("title"), "Moved");
    EXPECT_NEAR(moved.loadPosition("listen"), 7.5, 1e-6);
}

TEST_F(AudioFilesBaseLifecycleTests, MoveAssignmentPreservesState) {
    createAudio("chapter.wav", 1.0);
    AudioFilesBase a(tempDir.string());
    a.prepare();
    a.setBookMeta("key", "value");

    AudioFilesBase b(tempDir.string());
    b = std::move(a);

    EXPECT_EQ(b.bookMeta("key"), "value");
    EXPECT_EQ(b.fileCount(), 1);
}

TEST_F(AudioFilesBaseLifecycleTests, MovedFromObjectCanBeReassigned) {
    // The moved-from state is unspecified but must not be poisonous: assigning
    // a freshly prepared instance back into it must work.
    AudioFilesBase a(tempDir.string());
    a.prepare();
    a.setBookMeta("marker", "before");

    AudioFilesBase b(std::move(a));
    EXPECT_EQ(b.bookMeta("marker"), "before");

    AudioFilesBase c(tempDir.string());
    c.prepare();
    c.setBookMeta("marker", "after");
    a = std::move(c);
    EXPECT_EQ(a.bookMeta("marker"), "after");
}

TEST_F(AudioFilesBaseLifecycleTests, TwoInstancesOnSameBookCoexist) {
    // Two consumers (e.g. background transcription and interactive playback)
    // each hold their own AudioFilesBase over the same book. SQLite WAL
    // mode should allow both to prepare() and query without interfering.
    createAudio("chapter.wav", 1.0);
    AudioFilesBase a(tempDir.string());
    a.prepare();
    AudioFilesBase b(tempDir.string());
    b.prepare();

    EXPECT_EQ(a.fileCount(), b.fileCount());
    EXPECT_EQ(a.getFile(0).relPath, b.getFile(0).relPath);
    EXPECT_NEAR(a.totalSeconds(), b.totalSeconds(), 1e-6);
}
