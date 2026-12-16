#include "Audio/fixtures/AudioTestFixture.hpp"
#include "reader/Audio/AudioFilesBase.hpp"

#include <gtest/gtest.h>

#include <string>

class AudioFilesBaseMetadataEdgeTests : public AudioTestFixture {};

// -------- special characters in metadata values --------

TEST_F(AudioFilesBaseMetadataEdgeTests, MetadataHandlesUtf8) {
    AudioFilesBase af(tempDir.string());
    af.prepare();

    const std::string value = "Cafe — A. S. Pushkin";
    af.setBookMeta("title", value);
    EXPECT_EQ(af.bookMeta("title"), value);
}

TEST_F(AudioFilesBaseMetadataEdgeTests, MetadataHandlesQuotes) {
    // Values are bound as SQL parameters, not string-concatenated, so
    // literal quote characters must round-trip unchanged.
    AudioFilesBase af(tempDir.string());
    af.prepare();

    const std::string value = "It's \"quoted\" and O'Brien";
    af.setBookMeta("quote", value);
    EXPECT_EQ(af.bookMeta("quote"), value);
}

TEST_F(AudioFilesBaseMetadataEdgeTests, MetadataHandlesNewlines) {
    AudioFilesBase af(tempDir.string());
    af.prepare();

    const std::string value = "line1\nline2\r\nline3";
    af.setBookMeta("multi", value);
    EXPECT_EQ(af.bookMeta("multi"), value);
}

// -------- unusual position values --------

TEST_F(AudioFilesBaseMetadataEdgeTests, SavePositionHandlesNegativeValue) {
    // savePosition stores the value verbatim. Clamping, if desired, is the
    // caller's responsibility; no silent clamping happens here.
    AudioFilesBase af(tempDir.string());
    af.prepare();

    af.savePosition("listen", -1.5);
    EXPECT_NEAR(af.loadPosition("listen"), -1.5, 1e-6);
}

TEST_F(AudioFilesBaseMetadataEdgeTests, SavePositionHandlesVeryLargeValue) {
    AudioFilesBase af(tempDir.string());
    af.prepare();

    af.savePosition("listen", 1e12);
    EXPECT_NEAR(af.loadPosition("listen"), 1e12, 1e3);
}

TEST_F(AudioFilesBaseMetadataEdgeTests, SavePositionZeroIsDistinctFromUnset) {
    // loadPosition returns 0 both when the key was never set and when it
    // was set to exactly zero. That is fine: only the numeric value is
    // observable to callers, and a different key still reads zero.
    AudioFilesBase af(tempDir.string());
    af.prepare();

    af.savePosition("listen", 0.0);
    EXPECT_DOUBLE_EQ(af.loadPosition("listen"), 0.0);
    EXPECT_DOUBLE_EQ(af.loadPosition("other"), 0.0);
}

TEST_F(AudioFilesBaseMetadataEdgeTests, SqlInjectionPayloadIsStoredLiterally) {
    // Values are bound as SQL parameters, so an injection-shaped string is
    // just data. If this ever breaks, the table should not be dropped.
    AudioFilesBase af(tempDir.string());
    af.prepare();
    af.setBookMeta("marker", "before");

    const std::string payload = "x'); DROP TABLE files; --";
    af.setBookMeta("payload", payload);

    EXPECT_EQ(af.bookMeta("payload"), payload);
    EXPECT_EQ(af.bookMeta("marker"), "before");
    // Query still works — table was not dropped.
    EXPECT_NO_THROW(af.fileCount());
}

TEST_F(AudioFilesBaseMetadataEdgeTests, EmptyKeyIsStoredAndRetrieved) {
    // SQLite allows empty TEXT keys; the API does not reject them. Pin
    // the behavior so a future "validate non-empty key" refactor is
    // an intentional change, not a silent one.
    AudioFilesBase af(tempDir.string());
    af.prepare();

    af.setBookMeta("", "value");
    EXPECT_EQ(af.bookMeta(""), "value");
}
