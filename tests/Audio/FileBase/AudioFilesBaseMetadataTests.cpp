#include "Audio/fixtures/AudioTestFixture.hpp"
#include "reader/Audio/AudioFilesBase.hpp"

#include <gtest/gtest.h>

#include <stdexcept>
#include <string>

class AudioFilesBaseMetadataTests : public AudioTestFixture {};

// -------- savePosition / loadPosition --------

TEST_F(AudioFilesBaseMetadataTests, PositionApiWithoutPrepareThrows) {
    AudioFilesBase af(tempDir.string());
    EXPECT_THROW(af.savePosition("listen", 1.0), std::runtime_error);
    EXPECT_THROW(af.loadPosition("listen"), std::runtime_error);
}

TEST_F(AudioFilesBaseMetadataTests, LoadPositionWithNoSavedValueIsZero) {
    AudioFilesBase af(tempDir.string());
    af.prepare();
    EXPECT_DOUBLE_EQ(af.loadPosition("listen"), 0.0);
}

TEST_F(AudioFilesBaseMetadataTests, SaveAndLoadPositionRoundtrip) {
    AudioFilesBase af(tempDir.string());
    af.prepare();

    af.savePosition("listen", 12.345);
    EXPECT_NEAR(af.loadPosition("listen"), 12.345, 1e-6);
}

TEST_F(AudioFilesBaseMetadataTests, SavePositionOverwrites) {
    AudioFilesBase af(tempDir.string());
    af.prepare();

    af.savePosition("listen", 1.0);
    af.savePosition("listen", 2.0);
    EXPECT_NEAR(af.loadPosition("listen"), 2.0, 1e-6);
}

TEST_F(AudioFilesBaseMetadataTests, SavePositionKeysAreIndependent) {
    AudioFilesBase af(tempDir.string());
    af.prepare();

    af.savePosition(AudioFilesBase::kKeyListen, 1.5);
    af.savePosition(AudioFilesBase::kKeyTranscribe, 3.5);

    EXPECT_NEAR(af.loadPosition(AudioFilesBase::kKeyListen), 1.5, 1e-6);
    EXPECT_NEAR(af.loadPosition(AudioFilesBase::kKeyTranscribe), 3.5, 1e-6);
}

TEST_F(AudioFilesBaseMetadataTests, SavePositionZeroIsPreserved) {
    AudioFilesBase af(tempDir.string());
    af.prepare();
    af.savePosition("listen", 0.0);
    EXPECT_DOUBLE_EQ(af.loadPosition("listen"), 0.0);
}

TEST_F(AudioFilesBaseMetadataTests, LoadPositionWithCorruptedValueReturnsZero) {
    // A non-numeric value stored under the position: namespace must be
    // treated as "no position" rather than causing an exception.
    AudioFilesBase af(tempDir.string());
    af.prepare();
    af.setBookMeta("position:listen", "not-a-number");
    EXPECT_DOUBLE_EQ(af.loadPosition("listen"), 0.0);
}

// -------- bookMeta / setBookMeta --------

TEST_F(AudioFilesBaseMetadataTests, BookMetaApiWithoutPrepareThrows) {
    AudioFilesBase af(tempDir.string());
    EXPECT_THROW(af.bookMeta("any"), std::runtime_error);
    EXPECT_THROW(af.setBookMeta("any", "value"), std::runtime_error);
}

TEST_F(AudioFilesBaseMetadataTests, BookMetaMissingKeyReturnsEmpty) {
    AudioFilesBase af(tempDir.string());
    af.prepare();
    EXPECT_EQ(af.bookMeta("never_set"), "");
}

TEST_F(AudioFilesBaseMetadataTests, SetAndGetBookMetaRoundtrip) {
    AudioFilesBase af(tempDir.string());
    af.prepare();

    af.setBookMeta("title", "My Book");
    EXPECT_EQ(af.bookMeta("title"), "My Book");
}

TEST_F(AudioFilesBaseMetadataTests, SetBookMetaOverwrites) {
    AudioFilesBase af(tempDir.string());
    af.prepare();

    af.setBookMeta("key", "v1");
    af.setBookMeta("key", "v2");
    EXPECT_EQ(af.bookMeta("key"), "v2");
}

TEST_F(AudioFilesBaseMetadataTests, BookMetaKeysAreIndependent) {
    AudioFilesBase af(tempDir.string());
    af.prepare();

    af.setBookMeta("a", "1");
    af.setBookMeta("b", "2");
    EXPECT_EQ(af.bookMeta("a"), "1");
    EXPECT_EQ(af.bookMeta("b"), "2");
}

TEST_F(AudioFilesBaseMetadataTests, MetadataPersistsAcrossInstances) {
    {
        AudioFilesBase af(tempDir.string());
        af.prepare();
        af.setBookMeta("title", "Persistent");
        af.savePosition("listen", 42.5);
    }
    {
        AudioFilesBase af(tempDir.string());
        af.prepare();
        EXPECT_EQ(af.bookMeta("title"), "Persistent");
        EXPECT_NEAR(af.loadPosition("listen"), 42.5, 1e-6);
    }
}

TEST_F(AudioFilesBaseMetadataTests, SetBookMetaWithEmptyValueStoresEmpty) {
    AudioFilesBase af(tempDir.string());
    af.prepare();
    af.setBookMeta("key", "");
    EXPECT_EQ(af.bookMeta("key"), "");
}
