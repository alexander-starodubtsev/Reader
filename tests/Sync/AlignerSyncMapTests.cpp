#include "reader/Sync/Aligner.hpp"
#include "reader/Sync/SyncMap.hpp"
#include "reader/Sync/Transcript.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace {

std::vector<std::string> makeWordList(int count, const std::string& prefix = "w") {
    std::vector<std::string> words;
    words.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
        words.push_back(prefix + std::to_string(i));
    }
    return words;
}

std::vector<TextTokenRef> makeRefs(const std::vector<std::string>& words, int64_t baseGlobal = 0,
                                   int64_t nodeId = 1) {
    std::vector<TextTokenRef> refs;
    refs.reserve(words.size());
    size_t offset = 0;
    for (size_t i = 0; i < words.size(); ++i) {
        TextTokenRef ref;
        ref.globalIndex = baseGlobal + static_cast<int64_t>(i);
        ref.nodeId = nodeId;
        ref.tokenIndex = static_cast<int>(i);
        ref.text = words[i];
        ref.displayStart = offset;
        ref.displayEnd = offset + words[i].size();
        offset = ref.displayEnd + 1;
        refs.push_back(std::move(ref));
    }
    return refs;
}

std::vector<TranscriptToken> makeTranscriptTokens(const std::vector<std::string>& words,
                                                  double startSeconds = 0.0,
                                                  double stepSeconds = 0.5) {
    std::vector<TranscriptToken> out;
    out.reserve(words.size());
    for (size_t i = 0; i < words.size(); ++i) {
        TranscriptToken token;
        token.text = words[i];
        token.startSeconds = startSeconds + static_cast<double>(i) * stepSeconds;
        token.endSeconds = token.startSeconds + stepSeconds * 0.8;
        token.confidence = 0.9;
        out.push_back(std::move(token));
    }
    return out;
}

Anchor makeAnchor(double audioSeconds, int64_t globalTokenIndex,
                  AnchorStatus status = AnchorStatus::Confirmed, double confidence = 0.9,
                  size_t charOffset = 0) {
    Anchor anchor;
    anchor.audioSeconds = audioSeconds;
    anchor.nodeId = 1;
    anchor.tokenIndex = static_cast<int>(globalTokenIndex);
    anchor.globalTokenIndex = globalTokenIndex;
    anchor.charOffset = charOffset;
    anchor.confidence = confidence;
    anchor.status = status;
    return anchor;
}

} // namespace

TEST(TranscriptFlattenTest, FlattensWordsAndFallbackSegmentText) {
    TranscriptResult transcript;
    TranscriptSegment first;
    first.startSeconds = 1.0;
    first.endSeconds = 2.0;
    first.text = "Hello, world!";
    first.words.push_back(TranscriptWord{1.0, 1.5, "Hello,", 0.9});
    first.words.push_back(TranscriptWord{1.5, 2.0, "world!", 0.8});
    transcript.segments.push_back(first);

    TranscriptSegment second;
    second.startSeconds = 3.0;
    second.endSeconds = 4.0;
    second.text = "One two";
    transcript.segments.push_back(second);

    TranscriptSegment punctuationOnly;
    punctuationOnly.startSeconds = 5.0;
    punctuationOnly.endSeconds = 6.0;
    punctuationOnly.text = "!!!";
    transcript.segments.push_back(punctuationOnly);

    EXPECT_EQ(transcript.fullText(), "Hello, world!One two!!!");

    const auto tokens = flattenTranscriptTokens(transcript);
    ASSERT_EQ(tokens.size(), 4U);
    EXPECT_EQ(tokens[0].text, "hello");
    EXPECT_DOUBLE_EQ(tokens[0].startSeconds, 1.0);
    EXPECT_DOUBLE_EQ(tokens[0].endSeconds, 1.5);
    EXPECT_DOUBLE_EQ(tokens[0].confidence, 0.9);
    EXPECT_EQ(tokens[1].text, "world");
    EXPECT_DOUBLE_EQ(tokens[1].startSeconds, 1.5);
    EXPECT_DOUBLE_EQ(tokens[1].endSeconds, 2.0);
    EXPECT_DOUBLE_EQ(tokens[1].confidence, 0.8);
    EXPECT_EQ(tokens[2].text, "one");
    EXPECT_DOUBLE_EQ(tokens[2].startSeconds, 3.0);
    EXPECT_DOUBLE_EQ(tokens[2].endSeconds, 3.5);
    EXPECT_EQ(tokens[3].text, "two");
    EXPECT_DOUBLE_EQ(tokens[3].startSeconds, 3.5);
    EXPECT_DOUBLE_EQ(tokens[3].endSeconds, 4.0);
}

TEST(AlignerTest, AlignsExactSequenceAtExpectedPosition) {
    const auto allWords = makeWordList(200);
    const auto refs = makeRefs(allWords);
    const std::vector<std::string> transcriptWords(allWords.begin() + 100, allWords.begin() + 120);
    const auto transcriptTokens = makeTranscriptTokens(transcriptWords);

    Anchor previous = makeAnchor(0.0, 100);
    const auto result = Aligner::align(refs, transcriptTokens, &previous, 0.0, 5.0, 110);

    EXPECT_TRUE(result.hasAlignment);
    EXPECT_TRUE(result.accepted);
    EXPECT_EQ(result.reason, "aligned");
    EXPECT_EQ(result.matchedTokens, 20);
    EXPECT_EQ(result.transcriptTokens, 20);
    EXPECT_EQ(result.candidate.globalTokenIndex, 110);
    EXPECT_EQ(result.candidate.nodeId, 1);
    EXPECT_EQ(result.candidate.tokenIndex, 110);
    EXPECT_DOUBLE_EQ(result.candidate.audioSeconds, 5.0);
    EXPECT_NEAR(result.confidence, 1.0, 1e-6);
    EXPECT_EQ(result.candidate.status, AnchorStatus::Confirmed);
    EXPECT_EQ(result.windowStartGlobal, 0);
    EXPECT_EQ(result.windowEndGlobal, 199);
    EXPECT_FALSE(result.usedGlobalFallback);
}

TEST(AlignerTest, AlignsWithSubstitutionsInsertionsAndDeletions) {
    auto allWords = makeWordList(100);
    const std::vector<std::string> windowWords(allWords.begin() + 60, allWords.begin() + 100);
    const auto refs = makeRefs(windowWords, /*baseGlobal=*/60);

    std::vector<std::string> noisyTranscript;
    for (size_t i = 0; i < windowWords.size(); ++i) {
        if (i % 13 == 0) {
            continue; // omitted word (deletion in transcript)
        }
        if (i == 7) {
            noisyTranscript.push_back("noise"); // extra ASR token
        }
        if (i % 11 == 3) {
            noisyTranscript.push_back("zzzz"); // substitution
        } else {
            noisyTranscript.push_back(windowWords[i]);
        }
    }

    const auto result =
        Aligner::align(refs, makeTranscriptTokens(noisyTranscript), nullptr, 0.0, 9.0, 80);

    EXPECT_TRUE(result.hasAlignment);
    EXPECT_TRUE(result.accepted);
    EXPECT_GE(result.matchedTokens, 30);
    EXPECT_GT(result.confidence, 0.45);
    ASSERT_GE(result.candidate.globalTokenIndex, 0);
    EXPECT_GE(result.candidate.globalTokenIndex, 76);
    EXPECT_LE(result.candidate.globalTokenIndex, 84);
}

TEST(AlignerTest, RejectsUnrelatedTranscript) {
    const auto refs = makeRefs(makeWordList(50));
    const auto transcriptTokens = makeTranscriptTokens(makeWordList(20, "zzz"));

    const auto result = Aligner::align(refs, transcriptTokens, nullptr, 0.0, 5.0, 25);

    EXPECT_FALSE(result.hasAlignment);
    EXPECT_FALSE(result.accepted);
    EXPECT_EQ(result.reason, "no_alignment");
    EXPECT_LT(result.confidence, 0.45);
}

TEST(AlignerTest, LowConfidenceMatchIsNotAccepted) {
    const auto words = makeWordList(50);
    const auto refs = makeRefs(words);
    auto transcriptWords = makeWordList(20, "zzz");
    transcriptWords[10] = words[25];

    const auto result =
        Aligner::align(refs, makeTranscriptTokens(transcriptWords), nullptr, 0.0, 5.0, 25);

    EXPECT_TRUE(result.hasAlignment);
    EXPECT_FALSE(result.accepted);
    EXPECT_EQ(result.reason, "low_confidence");
    EXPECT_GT(result.matchedTokens, 0);
    EXPECT_LT(result.confidence, 0.45);
    EXPECT_EQ(result.candidate.status, AnchorStatus::Tentative);
}

TEST(AlignerTest, DuplicateTextLowersConfidenceToTentative) {
    const auto phrase = makeWordList(20, "a");
    std::vector<std::string> windowWords = makeWordList(20, "f");
    windowWords.insert(windowWords.end(), phrase.begin(), phrase.end());
    const auto filler = makeWordList(40, "m");
    windowWords.insert(windowWords.end(), filler.begin(), filler.end());
    windowWords.insert(windowWords.end(), phrase.begin(), phrase.end());

    const auto refs = makeRefs(windowWords);
    const auto transcriptTokens = makeTranscriptTokens(phrase);

    const auto result = Aligner::align(refs, transcriptTokens, nullptr, 0.0, 5.0, 30);

    EXPECT_TRUE(result.hasAlignment);
    EXPECT_TRUE(result.accepted);
    EXPECT_EQ(result.candidate.status, AnchorStatus::Tentative);
    EXPECT_NEAR(result.confidence, 0.5, 0.05);
    EXPECT_EQ(result.matchedTokens, 20);
    EXPECT_DOUBLE_EQ(result.candidateMargin, 0.0);
}

TEST(AlignerTest, EmptyInputsFailCleanly) {
    const auto emptyResult =
        Aligner::align({}, makeTranscriptTokens({"word"}), nullptr, 0.0, 0.0, 0);
    EXPECT_FALSE(emptyResult.hasAlignment);
    EXPECT_EQ(emptyResult.reason, "empty_text_window");

    const auto refs = makeRefs(makeWordList(10));
    const auto emptyTranscript = Aligner::align(refs, {}, nullptr, 0.0, 0.0, 0);
    EXPECT_FALSE(emptyTranscript.hasAlignment);
    EXPECT_EQ(emptyTranscript.reason, "empty_transcript");
}

// ===========================================================================
// SyncMap
// ===========================================================================

TEST(SyncMapTest, EmptyMapReturnsNullopt) {
    const SyncMap map;
    EXPECT_TRUE(map.empty());
    EXPECT_EQ(map.size(), 0U);
    EXPECT_FALSE(map.audioToText(10.0).has_value());
    EXPECT_FALSE(map.textToAudio(TextPosition{}).has_value());
    EXPECT_FALSE(map.audioInterval(10.0).has_value());
    EXPECT_TRUE(map.isMonotonic());
}

TEST(SyncMapTest, FromAnchorsSortsFiltersAndEnforcesMonotonicity) {
    std::vector<Anchor> anchors = {
        makeAnchor(20.0, 200), makeAnchor(10.0, 100, AnchorStatus::Rejected),
        makeAnchor(10.0, 100), makeAnchor(-5.0, 50),
        makeAnchor(30.0, 150), // non-monotonic text after 200 at earlier audio
        makeAnchor(40.0, 400),
    };
    const SyncMap map = SyncMap::fromAnchors(anchors);
    ASSERT_EQ(map.size(), 3U);
    EXPECT_DOUBLE_EQ(map.anchors()[0].audioSeconds, 10.0);
    EXPECT_DOUBLE_EQ(map.anchors()[1].audioSeconds, 20.0);
    EXPECT_DOUBLE_EQ(map.anchors()[2].audioSeconds, 40.0);
    EXPECT_EQ(map.anchors()[0].globalTokenIndex, 100);
    EXPECT_EQ(map.anchors()[1].globalTokenIndex, 200);
    EXPECT_EQ(map.anchors()[2].globalTokenIndex, 400);
    EXPECT_TRUE(map.isMonotonic());
}

TEST(SyncMapTest, AudioToTextInterpolatesAndClamps) {
    SyncMap map(std::vector<Anchor>{makeAnchor(10.0, 100, AnchorStatus::Confirmed, 0.9, 1000),
                                    makeAnchor(20.0, 200, AnchorStatus::Confirmed, 0.9, 2000)});
    ASSERT_EQ(map.size(), 2U);

    const auto before = map.audioToText(0.0);
    ASSERT_TRUE(before.has_value());
    EXPECT_EQ(before.value().globalTokenIndex, 100);
    EXPECT_EQ(before.value().charOffset, 1000U);

    const auto middle = map.audioToText(15.0);
    ASSERT_TRUE(middle.has_value());
    EXPECT_EQ(middle.value().globalTokenIndex, 150);
    EXPECT_EQ(middle.value().charOffset, 1500U);

    const auto after = map.audioToText(999.0);
    ASSERT_TRUE(after.has_value());
    EXPECT_EQ(after.value().globalTokenIndex, 200);
    EXPECT_EQ(after.value().charOffset, 2000U);
}

TEST(SyncMapTest, TextToAudioInterpolatesAndRejectsOutsideRange) {
    SyncMap map(std::vector<Anchor>{makeAnchor(10.0, 100, AnchorStatus::Confirmed, 0.9, 1000),
                                    makeAnchor(20.0, 200, AnchorStatus::Confirmed, 0.9, 2000)});

    const auto middle = map.textToAudio(TextPosition{-1, -1, 150, 1500});
    ASSERT_TRUE(middle.has_value());
    EXPECT_DOUBLE_EQ(middle.value(), 15.0);

    const auto exactStart = map.textToAudio(TextPosition{-1, -1, 100, 1000});
    ASSERT_TRUE(exactStart.has_value());
    EXPECT_DOUBLE_EQ(exactStart.value(), 10.0);

    const auto exactEnd = map.textToAudio(TextPosition{-1, -1, 200, 2000});
    ASSERT_TRUE(exactEnd.has_value());
    EXPECT_DOUBLE_EQ(exactEnd.value(), 20.0);

    EXPECT_FALSE(map.textToAudio(TextPosition{-1, -1, 50, 500}).has_value());
    EXPECT_FALSE(map.textToAudio(TextPosition{-1, -1, 250, 2500}).has_value());
    EXPECT_TRUE(map.textToAudio(TextPosition{-1, -1, 150, 1900}).has_value());

    const auto byGlobal = map.textToAudio(150);
    ASSERT_TRUE(byGlobal.has_value());
    EXPECT_DOUBLE_EQ(byGlobal.value(), 15.0);
}

TEST(SyncMapTest, CharOffsetInterpolationWithinSameGlobalToken) {
    SyncMap map(std::vector<Anchor>{makeAnchor(10.0, 100, AnchorStatus::Confirmed, 0.9, 0),
                                    makeAnchor(20.0, 100, AnchorStatus::Confirmed, 0.9, 100)});
    ASSERT_EQ(map.size(), 2U);
    EXPECT_TRUE(map.isMonotonic());

    const auto position = map.audioToText(15.0);
    ASSERT_TRUE(position.has_value());
    EXPECT_EQ(position.value().globalTokenIndex, 100);
    EXPECT_EQ(position.value().charOffset, 50U);

    const auto time = map.textToAudio(TextPosition{-1, -1, 100, 50});
    ASSERT_TRUE(time.has_value());
    EXPECT_DOUBLE_EQ(time.value(), 15.0);
}

TEST(SyncMapTest, SingleAnchorAndAudioInterval) {
    const SyncMap single(std::vector<Anchor>{makeAnchor(30.0, 40)});
    ASSERT_EQ(single.size(), 1U);
    const auto pos = single.audioToText(0.0);
    ASSERT_TRUE(pos.has_value());
    EXPECT_EQ(pos.value().globalTokenIndex, 40);
    EXPECT_EQ(single.audioToText(100.0).value().globalTokenIndex, 40);
    EXPECT_DOUBLE_EQ(single.textToAudio(TextPosition{-1, -1, 40, 0}).value(), 30.0);
    EXPECT_FALSE(single.audioInterval(30.0).has_value());

    SyncMap map(
        std::vector<Anchor>{makeAnchor(10.0, 100), makeAnchor(20.0, 200), makeAnchor(30.0, 300)});
    const auto interval = map.audioInterval(15.0);
    ASSERT_TRUE(interval.has_value());
    EXPECT_DOUBLE_EQ(interval.value().first.audioSeconds, 10.0);
    EXPECT_DOUBLE_EQ(interval.value().second.audioSeconds, 20.0);
    EXPECT_FALSE(map.audioInterval(5.0).has_value());
    EXPECT_FALSE(map.audioInterval(35.0).has_value());
    const auto lastInterval = map.audioInterval(30.0);
    ASSERT_TRUE(lastInterval.has_value());
    EXPECT_DOUBLE_EQ(lastInterval.value().first.audioSeconds, 20.0);
    EXPECT_DOUBLE_EQ(lastInterval.value().second.audioSeconds, 30.0);
}
