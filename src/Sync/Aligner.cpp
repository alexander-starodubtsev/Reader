#include "reader/Sync/Aligner.hpp"

#include "reader/Sync/SyncStore.hpp"
#include "reader/Text/TextNormalizer.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

std::vector<TranscriptToken> flattenTranscriptTokens(const TranscriptResult& transcript) {
    std::vector<TranscriptToken> out;
    for (const auto& segment : transcript.segments) {
        const double segStart = segment.startSeconds;
        const double segEnd = std::max(segStart, segment.endSeconds);
        if (!segment.words.empty()) {
            for (const auto& word : segment.words) {
                auto tokens = TextNormalizer::tokenize(word.text);
                if (tokens.empty()) {
                    continue;
                }
                const double wordStart = word.startSeconds;
                const double wordEnd = std::max(wordStart, word.endSeconds);
                const double span = wordEnd - wordStart;
                for (size_t i = 0; i < tokens.size(); ++i) {
                    const double fracStart =
                        static_cast<double>(i) / static_cast<double>(tokens.size());
                    const double fracEnd =
                        static_cast<double>(i + 1) / static_cast<double>(tokens.size());
                    TranscriptToken token;
                    token.text = std::move(tokens[i]);
                    token.startSeconds = wordStart + fracStart * span;
                    token.endSeconds = wordStart + fracEnd * span;
                    token.confidence = word.confidence;
                    out.push_back(std::move(token));
                }
            }
        } else {
            auto tokens = TextNormalizer::tokenize(segment.text);
            if (tokens.empty()) {
                continue;
            }
            const double span = segEnd - segStart;
            for (size_t i = 0; i < tokens.size(); ++i) {
                TranscriptToken token;
                token.text = std::move(tokens[i]);
                token.startSeconds =
                    segStart + (static_cast<double>(i) / static_cast<double>(tokens.size())) * span;
                token.endSeconds =
                    segStart +
                    (static_cast<double>(i + 1) / static_cast<double>(tokens.size())) * span;
                out.push_back(std::move(token));
            }
        }
    }
    return out;
}

namespace {

struct MatchedPair {
    int transcriptIndex = -1;
    int textIndex = -1;
    bool exact = false;
};

struct CandidateResult {
    bool valid = false;
    int diagonal = 0;
    double score = -std::numeric_limits<double>::infinity();
    int exactMatches = 0;
    int approximateMatches = 0;
    std::vector<MatchedPair> pairs;
};

double matchScore(const std::string& transcriptToken, const std::string& textToken, bool& exact) {
    if (transcriptToken == textToken) {
        exact = true;
        return 2.0;
    }
    exact = false;
    const size_t common = std::min(transcriptToken.size(), textToken.size());
    if (common >= 4) {
        size_t prefix = 0;
        while (prefix < common && transcriptToken[prefix] == textToken[prefix]) {
            ++prefix;
        }
        if (prefix >= 4 || (prefix >= 3 && common <= 5)) {
            return 0.25;
        }
    }
    return -1.0;
}

CandidateResult alignCandidate(const std::vector<TextTokenRef>& textTokens,
                               const std::vector<TranscriptToken>& transcriptTokens, int diagonal,
                               int bandWidth) {
    CandidateResult result;
    result.diagonal = diagonal;
    const int n = static_cast<int>(transcriptTokens.size());
    const int m = static_cast<int>(textTokens.size());
    if (n == 0 || m == 0) {
        return result;
    }
    const int band = std::max(1, bandWidth);
    const double gapPenalty = 1.0;
    const double negInf = -std::numeric_limits<double>::infinity();

    struct Row {
        int lo = 0;
        int hi = -1;
        std::vector<double> dp;
        std::vector<uint8_t> choice;
    };
    std::vector<Row> rows(static_cast<size_t>(n + 1));

    auto computeRange = [&](int i, int& lo, int& hi) {
        const int center = i + diagonal;
        lo = std::max(0, center - band);
        hi = std::min(m, center + band);
    };

    for (int i = 0; i <= n; ++i) {
        int lo = 0;
        int hi = -1;
        computeRange(i, lo, hi);
        Row& row = rows[static_cast<size_t>(i)];
        row.lo = lo;
        row.hi = hi;
        if (lo <= hi) {
            const size_t width = static_cast<size_t>(hi) - static_cast<size_t>(lo) + 1U;
            row.dp.assign(width, negInf);
            row.choice.assign(width, 0);
        }
    }

    if (rows[0].lo > rows[0].hi) {
        return result;
    }
    for (int j = rows[0].lo; j <= rows[0].hi; ++j) {
        rows[0].dp[static_cast<size_t>(j - rows[0].lo)] = 0.0;
    }

    auto getDp = [&](int i, int j) -> double {
        if (i < 0 || j < 0) {
            return negInf;
        }
        const Row& row = rows[static_cast<size_t>(i)];
        if (j < row.lo || j > row.hi) {
            return negInf;
        }
        return row.dp[static_cast<size_t>(j - row.lo)];
    };
    auto setCell = [&](Row& row, int j, double value, uint8_t choice) {
        const size_t idx = static_cast<size_t>(j - row.lo);
        row.dp[idx] = value;
        row.choice[idx] = choice;
    };

    for (int i = 1; i <= n; ++i) {
        Row& row = rows[static_cast<size_t>(i)];
        if (row.lo > row.hi) {
            return result;
        }
        const std::string& tToken = transcriptTokens[static_cast<size_t>(i - 1)].text;
        for (int j = row.lo; j <= row.hi; ++j) {
            double best = negInf;
            uint8_t bestChoice = 0;
            // Diagonal: consume both.
            if (j >= 1) {
                const double prev = getDp(i - 1, j - 1);
                if (std::isfinite(prev)) {
                    bool exact = false;
                    const double score =
                        prev +
                        matchScore(tToken, textTokens[static_cast<size_t>(j - 1)].text, exact);
                    if (score > best) {
                        best = score;
                        bestChoice = 1;
                    }
                }
            }
            // Up: transcript token not found in text (ASR extra word).
            {
                const double prev = getDp(i - 1, j);
                if (std::isfinite(prev)) {
                    const double score = prev - gapPenalty;
                    if (score > best) {
                        best = score;
                        bestChoice = 2;
                    }
                }
            }
            // Left: text word missing from transcript.
            if (j >= 1) {
                const double prev = getDp(i, j - 1);
                if (std::isfinite(prev)) {
                    const double score = prev - gapPenalty;
                    if (score > best) {
                        best = score;
                        bestChoice = 3;
                    }
                }
            }
            if (std::isfinite(best)) {
                setCell(row, j, best, bestChoice);
            }
        }
    }

    int bestJ = -1;
    double bestScore = negInf;
    const Row& lastRow = rows[static_cast<size_t>(n)];
    if (lastRow.lo > lastRow.hi) {
        return result;
    }
    for (int j = lastRow.lo; j <= lastRow.hi; ++j) {
        const double value = lastRow.dp[static_cast<size_t>(j - lastRow.lo)];
        if (value > bestScore) {
            bestScore = value;
            bestJ = j;
        }
    }
    if (bestJ < 0 || !std::isfinite(bestScore)) {
        return result;
    }

    result.valid = true;
    result.score = bestScore;

    int i = n;
    int j = bestJ;
    std::vector<MatchedPair> reversedPairs;
    while (i > 0) {
        const Row& row = rows[static_cast<size_t>(i)];
        if (j < row.lo || j > row.hi) {
            break;
        }
        const uint8_t choice = row.choice[static_cast<size_t>(j - row.lo)];
        if (choice == 1) {
            bool exact = false;
            const double pairScore = matchScore(transcriptTokens[static_cast<size_t>(i - 1)].text,
                                                textTokens[static_cast<size_t>(j - 1)].text, exact);
            if (pairScore > 0.0) {
                reversedPairs.push_back(MatchedPair{i - 1, j - 1, exact});
                if (exact) {
                    ++result.exactMatches;
                } else {
                    ++result.approximateMatches;
                }
            }
            --i;
            --j;
        } else if (choice == 2) {
            --i;
        } else if (choice == 3) {
            --j;
        } else {
            break;
        }
    }
    std::reverse(reversedPairs.begin(), reversedPairs.end());
    result.pairs = std::move(reversedPairs);
    return result;
}

} // namespace

AlignmentResult Aligner::align(const std::vector<TextTokenRef>& textTokens,
                               const std::vector<TranscriptToken>& transcriptTokens,
                               const Anchor* previousAnchor, double chunkStartSeconds,
                               double targetAudioSeconds, int64_t expectedGlobalToken,
                               const AlignmentConfig& config) {
    (void)chunkStartSeconds;
    AlignmentResult result;
    result.expectedGlobalToken = expectedGlobalToken;
    if (textTokens.empty()) {
        result.reason = "empty_text_window";
        return result;
    }
    result.windowStartGlobal = textTokens.front().globalIndex;
    result.windowEndGlobal = textTokens.back().globalIndex;
    if (transcriptTokens.empty()) {
        result.reason = "empty_transcript";
        return result;
    }

    const size_t transcriptCount = std::min(
        transcriptTokens.size(), static_cast<size_t>(std::max(1, config.maxTranscriptTokens)));
    std::vector<TranscriptToken> tokens(
        transcriptTokens.begin(), transcriptTokens.begin() + static_cast<long>(transcriptCount));
    result.transcriptTokens = static_cast<int>(tokens.size());

    // Seed candidate diagonals from tokens/n-grams that occur in the text window.
    std::unordered_set<std::string> needed;
    needed.reserve(tokens.size());
    for (const auto& token : tokens) {
        needed.insert(token.text);
    }
    std::unordered_map<std::string, std::vector<int>> textPositions;
    for (int j = 0; j < static_cast<int>(textTokens.size()); ++j) {
        const std::string& word = textTokens[static_cast<size_t>(j)].text;
        if (!needed.contains(word)) {
            continue;
        }
        auto& positions = textPositions[word];
        if (positions.size() < 128) {
            positions.push_back(j);
        }
    }

    std::unordered_map<int, double> votes;
    for (int i = 0; i < static_cast<int>(tokens.size()); ++i) {
        auto it = textPositions.find(tokens[static_cast<size_t>(i)].text);
        if (it == textPositions.end()) {
            continue;
        }
        const auto& positions = it->second;
        const double weight = 1.0 + 100.0 / static_cast<double>(positions.size() + 5);
        const size_t limit = std::min<size_t>(positions.size(), 64);
        for (size_t k = 0; k < limit; ++k) {
            const int diagonal = positions[k] - i;
            votes[diagonal] += weight;
        }
    }

    std::vector<std::pair<int, double>> sortedVotes(votes.begin(), votes.end());
    std::sort(sortedVotes.begin(), sortedVotes.end(), [](const auto& lhs, const auto& rhs) {
        if (lhs.second != rhs.second) {
            return lhs.second > rhs.second;
        }
        return lhs.first < rhs.first;
    });

    std::vector<int> candidates;
    const int band = std::max(1, config.bandWidth);
    const int m = static_cast<int>(textTokens.size());
    const int n = static_cast<int>(tokens.size());

    auto addCandidate = [&](int diagonal) {
        if (diagonal < -n - band || diagonal > m + band) {
            return;
        }
        for (int existing : candidates) {
            if (std::abs(existing - diagonal) <= std::max(1, band / 2)) {
                return;
            }
        }
        if (static_cast<int>(candidates.size()) < std::max(1, config.maxCandidates)) {
            candidates.push_back(diagonal);
        }
    };

    for (const auto& [diagonal, weight] : sortedVotes) {
        (void)weight;
        addCandidate(diagonal);
    }

    // Add a prediction-based diagonal if we know the expected global token.
    if (expectedGlobalToken >= 0) {
        const int64_t windowBase = textTokens.front().globalIndex;
        const double rate = config.defaultTokensPerSecond;
        const double firstTime = tokens.front().startSeconds;
        const double expectedStart =
            static_cast<double>(expectedGlobalToken) - rate * (targetAudioSeconds - firstTime);
        int predictedTextIndex =
            static_cast<int>(std::llround(expectedStart - static_cast<double>(windowBase)));
        predictedTextIndex = std::clamp(predictedTextIndex, 0, m);
        addCandidate(predictedTextIndex);
    }
    if (candidates.empty()) {
        addCandidate(0);
        addCandidate(std::max(0, (m - n) / 2));
    }

    CandidateResult best;
    CandidateResult second;
    for (int diagonal : candidates) {
        CandidateResult candidate = alignCandidate(textTokens, tokens, diagonal, band);
        if (!candidate.valid) {
            continue;
        }
        if (candidate.score > best.score) {
            second = best;
            best = std::move(candidate);
        } else if (candidate.score > second.score) {
            second = std::move(candidate);
        }
    }

    if (!best.valid || best.pairs.empty()) {
        result.reason = "no_alignment";
        return result;
    }

    // Pick the matched pair closest to the nominal anchor target time.
    const MatchedPair* chosen = nullptr;
    double bestDistance = std::numeric_limits<double>::infinity();
    for (const auto& pair : best.pairs) {
        const auto& token = tokens[static_cast<size_t>(pair.transcriptIndex)];
        const double mid = 0.5 * (token.startSeconds + token.endSeconds);
        double distance = std::fabs(mid - targetAudioSeconds);
        if (!pair.exact) {
            distance += 0.25; // Prefer exact matches when times are similar.
        }
        if (distance < bestDistance) {
            bestDistance = distance;
            chosen = &pair;
        }
    }
    if (chosen == nullptr) {
        result.reason = "no_matched_token";
        return result;
    }

    const TextTokenRef& textToken = textTokens[static_cast<size_t>(chosen->textIndex)];
    const TranscriptToken& transcriptToken = tokens[static_cast<size_t>(chosen->transcriptIndex)];

    const int totalTranscript = static_cast<int>(tokens.size());
    const double matchedFraction =
        (static_cast<double>(best.exactMatches) + 0.5 * best.approximateMatches) /
        static_cast<double>(std::max(1, totalTranscript));
    const double scoreRatio = std::clamp(
        best.score / (2.0 * static_cast<double>(std::max(1, totalTranscript))), 0.0, 1.0);
    double confidence = 0.6 * matchedFraction + 0.4 * scoreRatio;

    double margin = 0.0;
    double marginFactor = 1.0;
    if (second.valid && std::isfinite(second.score)) {
        margin = best.score - second.score;
        const double marginSpan = std::max(1.0, 0.5 * static_cast<double>(totalTranscript));
        marginFactor = std::clamp(0.5 + (margin / marginSpan) * 0.5, 0.5, 1.0);
    }
    confidence *= marginFactor;

    if (previousAnchor != nullptr && expectedGlobalToken >= 0) {
        const double drift =
            std::fabs(static_cast<double>(textToken.globalIndex - expectedGlobalToken));
        const double scale = std::max(50.0, 2.0 * static_cast<double>(config.baseWindowTokens));
        const double consistency = std::clamp(1.0 - drift / scale, 0.75, 1.0);
        confidence *= consistency;
    }
    confidence = std::clamp(confidence, 0.0, 1.0);

    Anchor anchor;
    anchor.audioSeconds = transcriptToken.startSeconds;
    anchor.nodeId = textToken.nodeId;
    anchor.tokenIndex = textToken.tokenIndex;
    anchor.globalTokenIndex = textToken.globalIndex;
    anchor.charOffset = textToken.displayStart;
    anchor.confidence = confidence;
    anchor.status =
        confidence >= config.confirmedThreshold ? AnchorStatus::Confirmed : AnchorStatus::Tentative;
    anchor.algorithmVersion = config.algorithmVersion;
    anchor.modelVersion = config.modelVersion;
    anchor.createdAt = currentUnixSeconds();
    anchor.updatedAt = anchor.createdAt;

    result.hasAlignment = true;
    result.candidate = anchor;
    result.confidence = confidence;
    result.score = best.score;
    result.candidateMargin = margin;
    result.matchedTokens = best.exactMatches;
    result.accepted = confidence >= config.tentativeThreshold;
    result.reason = result.accepted ? "aligned" : "low_confidence";
    return result;
}
