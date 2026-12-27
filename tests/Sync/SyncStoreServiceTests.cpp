#include "Common/BookStoreTestFixture.hpp"

#include "reader/Storage/BookStore.hpp"
#include "reader/Sync/Anchor.hpp"
#include "reader/Sync/SyncService.hpp"
#include "reader/Sync/SyncStore.hpp"
#include "reader/Sync/Transcript.hpp"
#include "reader/Text/TextImporter.hpp"
#include "reader/Text/TextStore.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace {

Anchor makeAnchor(double audioSeconds, int64_t token, AnchorStatus status = AnchorStatus::Confirmed,
                  double confidence = 0.9) {
    Anchor anchor;
    anchor.audioSeconds = audioSeconds;
    anchor.nodeId = 1;
    anchor.tokenIndex = static_cast<int>(token);
    anchor.globalTokenIndex = token;
    anchor.charOffset = static_cast<size_t>(token * 6);
    anchor.confidence = confidence;
    anchor.status = status;
    return anchor;
}

TranscriptCacheKey makeKey(const std::string& hash = "hash", const std::string& model = "tiny",
                           const std::string& language = "en", const std::string& options = "opt") {
    TranscriptCacheKey key;
    key.contentHash = hash;
    key.model = model;
    key.language = language;
    key.optionsHash = options;
    key.chunkStartSeconds = 0.0;
    key.chunkEndSeconds = 5.0;
    return key;
}

TranscriptResult sampleTranscript(double startSeconds, double endSeconds) {
    TranscriptResult result;
    result.language = "en";
    result.model = "tiny";
    result.chunkStartSeconds = startSeconds;
    result.chunkEndSeconds = endSeconds;

    TranscriptSegment segment;
    segment.startSeconds = startSeconds + 0.1;
    segment.endSeconds = startSeconds + 1.5;
    segment.text = "Hello world";

    TranscriptWord first;
    first.startSeconds = startSeconds + 0.2;
    first.endSeconds = startSeconds + 0.7;
    first.text = "Hello";
    first.confidence = 0.9;
    segment.words.push_back(first);

    TranscriptWord second;
    second.startSeconds = startSeconds + 0.8;
    second.endSeconds = startSeconds + 1.4;
    second.text = "world";
    second.confidence = 0.8;
    segment.words.push_back(second);
    result.segments.push_back(std::move(segment));
    return result;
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
    result.model = "tiny";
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

} // namespace

class SyncStoreServiceTest : public BookStoreTestFixture {
  protected:
    void SetUp() override {
        BookStoreTestFixture::SetUp();
        store = std::make_unique<BookStore>(tempDir.string());
        store->prepare();
    }

    void TearDown() override {
        store.reset();
        BookStoreTestFixture::TearDown();
    }

    std::unique_ptr<BookStore> store;
};

// ===========================================================================
// AnchorStore
// ===========================================================================

TEST_F(SyncStoreServiceTest, AnchorStoreValidatesAndPersistsMonotonicAnchors) {
    AnchorStore anchors(*store);
    EXPECT_EQ(anchors.count(), 0);
    EXPECT_TRUE(anchors.anchors().empty());
    EXPECT_FALSE(anchors.nearestAnchor(1.0).has_value());

    const auto invalidTime = anchors.addAnchor(makeAnchor(-1.0, 1));
    EXPECT_FALSE(invalidTime.has_value());
    const auto nanTime = anchors.addAnchor(makeAnchor(std::numeric_limits<double>::quiet_NaN(), 1));
    EXPECT_FALSE(nanTime.has_value());
    const auto invalidToken = anchors.addAnchor(makeAnchor(1.0, -1));
    EXPECT_FALSE(invalidToken.has_value());
    const auto invalidConfidence =
        anchors.addAnchor(makeAnchor(1.0, 1, AnchorStatus::Confirmed, 1.5));
    EXPECT_FALSE(invalidConfidence.has_value());
    const auto rejected = anchors.addAnchor(makeAnchor(1.0, 1, AnchorStatus::Rejected));
    EXPECT_FALSE(rejected.has_value());

    const auto first = anchors.addAnchor(makeAnchor(5.0, 10));
    ASSERT_TRUE(first.has_value());
    EXPECT_GT(first.value().id, 0);
    EXPECT_GT(first.value().createdAt, 0);

    const auto second = anchors.addAnchor(makeAnchor(15.0, 20, AnchorStatus::Tentative, 0.6));
    ASSERT_TRUE(second.has_value());
    EXPECT_EQ(anchors.count(), 2);
    EXPECT_EQ(anchors.anchorsWithStatus(AnchorStatus::Confirmed).size(), 1U);
    EXPECT_EQ(anchors.anchorsWithStatus(AnchorStatus::Tentative).size(), 1U);

    // Must keep strict text/audio monotonicity.
    EXPECT_FALSE(anchors.addAnchor(makeAnchor(7.0, 5)).has_value());
    EXPECT_FALSE(anchors.addAnchor(makeAnchor(7.0, 10)).has_value());
    EXPECT_FALSE(anchors.addAnchor(makeAnchor(18.0, 15)).has_value());
    EXPECT_FALSE(anchors.addAnchor(makeAnchor(18.0, 20)).has_value());

    // Same audio time replaces only when confidence is not lower.
    EXPECT_FALSE(anchors.addAnchor(makeAnchor(5.0, 11, AnchorStatus::Confirmed, 0.5)).has_value());
    const auto replacement = anchors.addAnchor(makeAnchor(5.0, 12, AnchorStatus::Confirmed, 0.95));
    ASSERT_TRUE(replacement.has_value());
    EXPECT_EQ(replacement.value().id, first.value().id);
    EXPECT_EQ(replacement.value().globalTokenIndex, 12);
    EXPECT_EQ(anchors.count(), 2);

    const auto nearest = anchors.nearestAnchor(14.0);
    ASSERT_TRUE(nearest.has_value());
    EXPECT_EQ(nearest.value().globalTokenIndex, 20);

    anchors.clear();
    EXPECT_EQ(anchors.count(), 0);
}

TEST_F(SyncStoreServiceTest, AnchorStoreHidesRejectedAnchorsWhenRequested) {
    AnchorStore anchors(*store);
    const auto confirmed = anchors.addAnchor(makeAnchor(10.0, 10));
    const auto tentative = anchors.addAnchor(makeAnchor(20.0, 20, AnchorStatus::Tentative, 0.5));
    ASSERT_TRUE(confirmed.has_value());
    ASSERT_TRUE(tentative.has_value());

    auto& db = store->db();
    db << "UPDATE anchors SET status = 'rejected' WHERE id = ?;" << confirmed.value().id;

    EXPECT_EQ(anchors.anchors(false).size(), 1U);
    EXPECT_EQ(anchors.anchors(true).size(), 2U);
    EXPECT_EQ(anchors.count(), 1);
    const auto nearest = anchors.nearestAnchor(10.0);
    ASSERT_TRUE(nearest.has_value());
    EXPECT_EQ(nearest.value().globalTokenIndex, 20);
    EXPECT_EQ(anchors.anchorsWithStatus(AnchorStatus::Rejected).size(), 1U);
}

// ===========================================================================
// TranscriptStore
// ===========================================================================

TEST_F(SyncStoreServiceTest, TranscriptStoreRoundTripsAndShiftsChunkTimes) {
    TranscriptStore transcripts(*store);
    auto key = makeKey();
    key.chunkStartSeconds = 10.0;
    key.chunkEndSeconds = 12.0;
    EXPECT_FALSE(transcripts.contains(key));
    EXPECT_FALSE(transcripts.get(key).has_value());

    const auto original = sampleTranscript(10.0, 12.0);
    transcripts.put(key, original);
    ASSERT_TRUE(transcripts.contains(key));

    const auto loaded = transcripts.get(key);
    ASSERT_TRUE(loaded.has_value());
    EXPECT_EQ(loaded.value().language, "en");
    EXPECT_EQ(loaded.value().model, "tiny");
    EXPECT_DOUBLE_EQ(loaded.value().chunkStartSeconds, 10.0);
    EXPECT_DOUBLE_EQ(loaded.value().chunkEndSeconds, 12.0);
    ASSERT_EQ(loaded.value().segments.size(), 1U);
    EXPECT_DOUBLE_EQ(loaded.value().segments[0].startSeconds, 10.1);
    EXPECT_DOUBLE_EQ(loaded.value().segments[0].endSeconds, 11.5);
    EXPECT_EQ(loaded.value().segments[0].text, "Hello world");
    ASSERT_EQ(loaded.value().segments[0].words.size(), 2U);
    EXPECT_EQ(loaded.value().segments[0].words[0].text, "Hello");
    EXPECT_DOUBLE_EQ(loaded.value().segments[0].words[0].startSeconds, 10.2);
    EXPECT_DOUBLE_EQ(loaded.value().segments[0].words[0].confidence, 0.9);

    // Cache key ignores chunk position: the same audio reused at another key
    // position is returned relative to that new chunk start.
    auto shiftedKey = key;
    shiftedKey.chunkStartSeconds = 100.0;
    shiftedKey.chunkEndSeconds = 102.0;
    EXPECT_EQ(TranscriptStore::cacheKey(key), TranscriptStore::cacheKey(shiftedKey));
    const auto shifted = transcripts.get(shiftedKey);
    ASSERT_TRUE(shifted.has_value());
    EXPECT_DOUBLE_EQ(shifted.value().chunkStartSeconds, 100.0);
    EXPECT_DOUBLE_EQ(shifted.value().chunkEndSeconds, 102.0);
    EXPECT_DOUBLE_EQ(shifted.value().segments[0].startSeconds, 100.1);
    EXPECT_DOUBLE_EQ(shifted.value().segments[0].words[0].startSeconds, 100.2);

    // Key dimensions isolate cached entries.
    EXPECT_FALSE(transcripts.contains(makeKey("hash", "base")));
    EXPECT_FALSE(transcripts.contains(makeKey("hash", "tiny", "ru")));
    EXPECT_FALSE(transcripts.contains(makeKey("hash", "tiny", "en", "other")));

    // Replacing replaces segments/words rather than duplicating them.
    TranscriptResult replacement;
    replacement.chunkStartSeconds = 0.0;
    replacement.chunkEndSeconds = 1.0;
    replacement.noSpeech = true;
    transcripts.put(key, replacement);
    const auto afterReplace = transcripts.get(key);
    ASSERT_TRUE(afterReplace.has_value());
    EXPECT_TRUE(afterReplace.value().noSpeech);
    EXPECT_TRUE(afterReplace.value().segments.empty());

    transcripts.remove(key);
    EXPECT_FALSE(transcripts.contains(key));
    transcripts.put(key, original);
    transcripts.put(makeKey("other"), original);
    transcripts.clear();
    EXPECT_FALSE(transcripts.contains(key));
    EXPECT_FALSE(transcripts.contains(makeKey("other")));
}

// ===========================================================================
// CoverageStore
// ===========================================================================

TEST_F(SyncStoreServiceTest, CoverageStoreTracksRangesVersionAndRetries) {
    CoverageStore coverage(*store);
    EXPECT_TRUE(coverage.ranges().empty());
    EXPECT_FALSE(coverage.isCovered(0.0, 5.0));
    EXPECT_TRUE(coverage.missingRanges(0.0, 5.0).empty());
    EXPECT_TRUE(coverage.missingRanges(10.0, 0.0).empty());

    coverage.markRange(0.0, 5.0, CoverageStatus::Processed, 1, "tiny");
    EXPECT_TRUE(coverage.isCovered(0.0, 5.0, 1));
    EXPECT_TRUE(coverage.isCovered(1.0, 4.0, 1));
    EXPECT_FALSE(coverage.isCovered(0.0, 6.0, 1));
    EXPECT_FALSE(coverage.isCovered(0.0, 5.0, 2));

    auto ranges = coverage.ranges();
    ASSERT_EQ(ranges.size(), 1U);
    EXPECT_EQ(ranges[0].status, CoverageStatus::Processed);
    EXPECT_EQ(ranges[0].modelVersion, "tiny");
    EXPECT_EQ(ranges[0].retryCount, 0);
    EXPECT_GT(ranges[0].updatedAt, 0);

    auto missing = coverage.missingRanges(12.0, 5.0, 1);
    ASSERT_EQ(missing.size(), 2U);
    EXPECT_DOUBLE_EQ(missing[0].first, 5.0);
    EXPECT_DOUBLE_EQ(missing[0].second, 10.0);
    EXPECT_DOUBLE_EQ(missing[1].first, 10.0);
    EXPECT_DOUBLE_EQ(missing[1].second, 12.0);

    coverage.markRange(5.0, 10.0, CoverageStatus::Failed, 1, "tiny", "decode failed");
    EXPECT_FALSE(coverage.isCovered(5.0, 10.0, 1));
    coverage.markRange(5.0, 10.0, CoverageStatus::Failed, 1, "tiny", "again");
    ranges = coverage.ranges();
    ASSERT_EQ(ranges.size(), 2U);
    EXPECT_EQ(ranges[1].status, CoverageStatus::Failed);
    EXPECT_EQ(ranges[1].retryCount, 1);
    EXPECT_EQ(ranges[1].error, "again");

    coverage.markRange(5.0, 10.0, CoverageStatus::Processed, 1, "tiny");
    EXPECT_TRUE(coverage.isCovered(5.0, 10.0, 1));
    EXPECT_EQ(coverage.ranges()[1].retryCount, 1);
    EXPECT_EQ(coverage.ranges()[1].status, CoverageStatus::Processed);

    EXPECT_TRUE(coverage.state("cursor").empty());
    coverage.setState("cursor", "5.0");
    EXPECT_EQ(coverage.state("cursor"), "5.0");
    coverage.setState("cursor", "10.0");
    EXPECT_EQ(coverage.state("cursor"), "10.0");

    EXPECT_EQ(coverageStatusName(CoverageStatus::Processed), "processed");
    EXPECT_EQ(coverageStatusName(CoverageStatus::Failed), "failed");
    EXPECT_EQ(coverageStatusName(CoverageStatus::Unresolved), "unresolved");
    EXPECT_EQ(coverageStatusFromName("processed"), CoverageStatus::Processed);
    EXPECT_EQ(coverageStatusFromName("failed"), CoverageStatus::Failed);
    EXPECT_EQ(coverageStatusFromName("unknown"), CoverageStatus::Unresolved);
}

// ===========================================================================
// SyncService
// ===========================================================================

TEST_F(SyncStoreServiceTest, AlignWithoutTextReportsNoText) {
    SyncService service(*store);
    TranscriptResult transcript = transcriptFromWords(wordList(4), 0, 4, 0.0);
    const auto result = service.alignTranscript(transcript);
    EXPECT_FALSE(result.accepted);
    EXPECT_FALSE(result.hasAlignment);
    EXPECT_EQ(result.reason, "no_text");
    EXPECT_TRUE(service.syncMap().empty());
}

TEST_F(SyncStoreServiceTest, AlignSilenceMarksCoverageProcessed) {
    TextImporter importer(*store);
    const auto words = wordList(10);
    ASSERT_TRUE(importer.importText(joinWords(words, 0, 10), "txt", "book.txt").imported);

    SyncService service(*store);
    TranscriptResult silence;
    silence.chunkStartSeconds = 3.0;
    silence.chunkEndSeconds = 8.0;
    silence.noSpeech = true;

    const auto result = service.alignTranscript(silence);
    EXPECT_FALSE(result.accepted);
    EXPECT_EQ(result.reason, "no_speech");
    EXPECT_TRUE(service.coverage().isCovered(3.0, 8.0));
    EXPECT_TRUE(service.syncMap().empty());
}

TEST_F(SyncStoreServiceTest, AlignTranscriptPersistsAnchorAndBuildsWorkingSyncMap) {
    TextImporter importer(*store);
    const auto words = wordList(20);
    ASSERT_TRUE(importer.importText(joinWords(words, 0, 20), "txt", "book.txt").imported);

    SyncService service(*store);
    AlignmentConfig config;
    config.nominalAnchorSeconds = 0.5;
    const auto firstTranscript = transcriptFromWords(words, 0, 6, 0.0);
    const auto result = service.alignTranscript(firstTranscript, config);
    ASSERT_TRUE(result.accepted);

    const auto anchors = service.anchors().anchors();
    ASSERT_EQ(anchors.size(), 1U);
    EXPECT_EQ(anchors[0].globalTokenIndex, result.candidate.globalTokenIndex);
    EXPECT_GE(anchors[0].globalTokenIndex, 0);
    EXPECT_LE(anchors[0].globalTokenIndex, 5);
    EXPECT_TRUE(service.coverage().isCovered(0.0, firstTranscript.chunkEndSeconds));

    const auto map = service.syncMap();
    EXPECT_EQ(map.size(), 1U);
    const auto position = service.audioToText(anchors[0].audioSeconds);
    ASSERT_TRUE(position.has_value());
    EXPECT_EQ(position.value().globalTokenIndex, anchors[0].globalTokenIndex);
    const auto audio = service.textToAudio(anchors[0].textPosition());
    ASSERT_TRUE(audio.has_value());
    EXPECT_DOUBLE_EQ(audio.value(), anchors[0].audioSeconds);
    const auto previous = service.previousAnchor(anchors[0].audioSeconds + 1.0);
    ASSERT_TRUE(previous.has_value());
    EXPECT_EQ(previous.value().id, anchors[0].id);

    // Second chunk later in the text creates a second monotonic anchor.
    const double secondStart = firstTranscript.chunkEndSeconds;
    const auto secondTranscript = transcriptFromWords(words, 8, 6, secondStart);
    const auto secondResult = service.alignTranscript(secondTranscript, config);
    ASSERT_TRUE(secondResult.accepted);
    EXPECT_EQ(secondResult.candidate.globalTokenIndex, 8);
    EXPECT_EQ(service.anchors().count(), 2);
    EXPECT_EQ(service.syncMap().size(), 2U);
    EXPECT_TRUE(service.coverage().isCovered(secondStart, secondTranscript.chunkEndSeconds));

    const auto mapWithTwo = service.syncMap();
    EXPECT_GT(mapWithTwo.anchors()[1].globalTokenIndex, mapWithTwo.anchors()[0].globalTokenIndex);
    const auto middle = mapWithTwo.audioToText(
        0.5 * (mapWithTwo.anchors()[0].audioSeconds + mapWithTwo.anchors()[1].audioSeconds));
    ASSERT_TRUE(middle.has_value());
    EXPECT_LE(middle.value().globalTokenIndex, mapWithTwo.anchors()[1].globalTokenIndex);
}

TEST_F(SyncStoreServiceTest, AlignLowConfidenceMarksUnresolvedCoverage) {
    TextImporter importer(*store);
    const auto words = wordList(20);
    ASSERT_TRUE(importer.importText(joinWords(words, 0, 20), "txt", "book.txt").imported);

    SyncService service(*store);
    TranscriptResult unrelated;
    unrelated.model = "tiny";
    unrelated.language = "en";
    unrelated.chunkStartSeconds = 0.0;
    TranscriptSegment segment;
    segment.startSeconds = 0.0;
    segment.endSeconds = 2.0;
    segment.text = "zzzz qqqq xxxx";
    for (int i = 0; i < 3; ++i) {
        TranscriptWord word;
        word.startSeconds = 0.5 * i;
        word.endSeconds = word.startSeconds + 0.4;
        if (i == 0) {
            word.text = "zzzz";
        } else if (i == 1) {
            word.text = "qqqq";
        } else {
            word.text = "xxxx";
        }
        word.confidence = 0.5;
        segment.words.push_back(std::move(word));
    }
    unrelated.segments.push_back(std::move(segment));
    unrelated.chunkEndSeconds = 2.0;

    const auto result = service.alignTranscript(unrelated);
    EXPECT_FALSE(result.accepted);
    EXPECT_TRUE(service.syncMap().empty());
    EXPECT_FALSE(service.coverage().isCovered(0.0, 2.0));
    const auto ranges = service.coverage().ranges();
    ASSERT_EQ(ranges.size(), 1U);
    EXPECT_EQ(ranges[0].status, CoverageStatus::Unresolved);
    EXPECT_FALSE(ranges[0].error.empty());

    const auto missing = service.coverage().missingRanges(10.0, 5.0);
    ASSERT_EQ(missing.size(), 2U);
    EXPECT_DOUBLE_EQ(missing[0].first, 0.0);
    EXPECT_DOUBLE_EQ(missing[0].second, 5.0);
}

TEST_F(SyncStoreServiceTest, AlignThatViolatesMonotonicityBecomesUnresolved) {
    TextImporter importer(*store);
    const auto words = wordList(30);
    ASSERT_TRUE(importer.importText(joinWords(words, 0, 30), "txt", "book.txt").imported);

    SyncService service(*store);
    const auto existing = service.anchors().addAnchor(makeAnchor(10.0, 20));
    ASSERT_TRUE(existing.has_value());

    // Transcript speaks the beginning of the book at a later audio time.
    const auto transcript = transcriptFromWords(words, 0, 4, 20.0);
    AlignmentConfig config;
    config.allowGlobalFallback = false;
    const auto result = service.alignTranscript(transcript, config);
    EXPECT_FALSE(result.accepted);
    EXPECT_EQ(result.reason, "monotonic_conflict");
    EXPECT_EQ(service.anchors().count(), 1);
    const auto ranges = service.coverage().ranges();
    ASSERT_EQ(ranges.size(), 1U);
    EXPECT_EQ(ranges[0].status, CoverageStatus::Unresolved);
    EXPECT_EQ(ranges[0].error, "monotonic_conflict");
}

TEST_F(SyncStoreServiceTest, AudioDurationReadsSharedFilesTable) {
    SyncService service(*store);
    EXPECT_DOUBLE_EQ(service.audioDuration(), 0.0);

    auto& db = store->db();
    db << "INSERT INTO files(rel_path, idx, duration, sample_rate, channels, codec, "
          "bitrate, size, mtime, title) VALUES('a.mp3', 0, 62.5, 44100, 1, 'mp3', "
          "128000, 1000, 1, 'a');";
    db << "INSERT INTO files(rel_path, idx, duration, sample_rate, channels, codec, "
          "bitrate, size, mtime, title) VALUES('b.mp3', 1, 37.5, 44100, 1, 'mp3', "
          "128000, 1000, 1, 'b');";
    EXPECT_DOUBLE_EQ(service.audioDuration(), 100.0);
}
