#include "reader/Sync/SyncService.hpp"

#include "reader/Logging/logging.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

std::vector<TextTokenRef> toRefs(const std::vector<TextToken>& tokens) {
    std::vector<TextTokenRef> refs;
    refs.reserve(tokens.size());
    for (const auto& token : tokens) {
        TextTokenRef ref;
        ref.globalIndex = token.globalIndex;
        ref.nodeId = token.nodeId;
        ref.tokenIndex = token.tokenIndex;
        ref.text = token.text;
        ref.displayStart = token.displayStart;
        ref.displayEnd = token.displayEnd;
        refs.push_back(std::move(ref));
    }
    return refs;
}

} // namespace

SyncService::SyncService(BookStore& store)
    : store_(&store), textStore_(store), anchorStore_(store), transcriptStore_(store),
      coverageStore_(store) {}

AnchorStore& SyncService::anchors() { return anchorStore_; }
const AnchorStore& SyncService::anchors() const { return anchorStore_; }
TranscriptStore& SyncService::transcripts() { return transcriptStore_; }
const TranscriptStore& SyncService::transcripts() const { return transcriptStore_; }
CoverageStore& SyncService::coverage() { return coverageStore_; }
const CoverageStore& SyncService::coverage() const { return coverageStore_; }

AlignmentResult SyncService::alignTranscript(const TranscriptResult& transcript,
                                             const AlignmentConfig& config) {
    auto logger = Logging::Get();

    AlignmentResult failure;
    auto doc = textStore_.document();
    if (!doc.has_value()) {
        failure.reason = "no_text";
        return failure;
    }

    const auto transcriptTokens = flattenTranscriptTokens(transcript);
    const double chunkStart = transcript.chunkStartSeconds;
    double chunkEnd = transcript.chunkEndSeconds;
    if (chunkEnd <= chunkStart && !transcriptTokens.empty()) {
        chunkEnd = std::max(chunkStart, transcriptTokens.back().endSeconds);
    }
    if (chunkEnd < chunkStart) {
        chunkEnd = chunkStart;
    }

    if (transcriptTokens.empty() || transcript.noSpeech) {
        if (chunkEnd > chunkStart) {
            coverageStore_.markRange(
                chunkStart, chunkEnd, CoverageStatus::Processed, config.algorithmVersion,
                !config.modelVersion.empty() ? config.modelVersion : transcript.model);
        }
        failure.reason = "no_speech";
        return failure;
    }

    const int64_t totalTokens = doc->tokenCount;
    if (totalTokens <= 0) {
        if (chunkEnd > chunkStart) {
            coverageStore_.markRange(chunkStart, chunkEnd, CoverageStatus::Unresolved,
                                     config.algorithmVersion, config.modelVersion, "empty_text");
        }
        failure.reason = "empty_text";
        return failure;
    }

    double targetAudio = chunkStart + config.nominalAnchorSeconds;
    if (chunkEnd > chunkStart) {
        targetAudio = std::min(targetAudio, chunkEnd);
        targetAudio = std::max(targetAudio, chunkStart);
    }

    // Locate previous active anchor and estimate local speaking rate.
    const auto allAnchors = anchorStore_.anchors(false);
    std::optional<Anchor> previousAnchor;
    std::optional<Anchor> anchorBeforePrevious;
    for (const auto& anchor : allAnchors) {
        if (anchor.audioSeconds <= chunkStart + 1e-6) {
            if (previousAnchor.has_value()) {
                anchorBeforePrevious = previousAnchor;
            }
            previousAnchor = anchor;
        } else {
            break;
        }
    }

    double rate = config.defaultTokensPerSecond;
    if (previousAnchor.has_value() && anchorBeforePrevious.has_value()) {
        const double dt = previousAnchor->audioSeconds - anchorBeforePrevious->audioSeconds;
        const double dtTokens = static_cast<double>(previousAnchor->globalTokenIndex -
                                                    anchorBeforePrevious->globalTokenIndex);
        if (dt > 0.1 && dtTokens > 0.0) {
            const double measured = dtTokens / dt;
            if (measured >= 0.3 && measured <= 15.0) {
                rate = measured;
            }
        }
    }

    int64_t expectedToken = 0;
    if (previousAnchor.has_value()) {
        const double amount = rate * (targetAudio - previousAnchor->audioSeconds);
        expectedToken =
            previousAnchor->globalTokenIndex + static_cast<int64_t>(std::llround(amount));
    } else {
        const double duration = audioDuration();
        if (duration > 0.0) {
            expectedToken = static_cast<int64_t>(
                std::llround(static_cast<double>(totalTokens) * targetAudio / duration));
        }
    }
    expectedToken = std::clamp<int64_t>(expectedToken, 0, totalTokens - 1);

    const double firstTokenTime = transcriptTokens.front().startSeconds;
    const double expectedStart =
        static_cast<double>(expectedToken) - rate * (targetAudio - firstTokenTime);

    AlignmentConfig localConfig = config;
    localConfig.defaultTokensPerSecond = rate;
    if (localConfig.modelVersion.empty()) {
        localConfig.modelVersion = transcript.model;
    }

    AlignmentResult best;
    bool haveBest = false;
    bool acceptedFound = false;
    AlignmentResult acceptedResult;

    const int total = static_cast<int>(totalTokens);
    const int baseWindow = std::max(16, config.baseWindowTokens);
    const int expansions = std::max(0, config.maxWindowExpansions);

    for (int attempt = 0; attempt <= expansions; ++attempt) {
        const int window = baseWindow << std::min(attempt, 10);
        const double centerLow = std::min(expectedStart, static_cast<double>(expectedToken));
        const double centerHigh = std::max(expectedStart, static_cast<double>(expectedToken));
        int low = static_cast<int>(std::floor(centerLow)) - window;
        int high = static_cast<int>(std::ceil(centerHigh)) + window +
                   static_cast<int>(transcriptTokens.size());
        low = std::clamp(low, 0, total);
        high = std::clamp(high, 0, total);
        if (low >= high) {
            low = std::clamp(static_cast<int>(expectedToken) - window, 0, total);
            high = std::clamp(static_cast<int>(expectedToken) + window + 1, 0, total);
        }
        if (low >= high) {
            continue;
        }
        const auto windowTokens = textStore_.tokensInRange(low, high);
        if (windowTokens.empty()) {
            continue;
        }
        AlignmentResult candidate =
            Aligner::align(toRefs(windowTokens), transcriptTokens,
                           previousAnchor.has_value() ? &*previousAnchor : nullptr, chunkStart,
                           targetAudio, expectedToken, localConfig);
        candidate.expansions = attempt;
        if ((!haveBest) || candidate.confidence > best.confidence ||
            (!best.accepted && candidate.accepted)) {
            best = candidate;
            haveBest = candidate.hasAlignment || !best.hasAlignment;
        }
        if (candidate.accepted) {
            acceptedResult = candidate;
            acceptedFound = true;
            best = candidate;
            break;
        }
    }

    if (!acceptedFound && config.allowGlobalFallback && total > 0) {
        const auto allTokens = textStore_.tokensInRange(0, totalTokens);
        if (!allTokens.empty()) {
            AlignmentResult candidate =
                Aligner::align(toRefs(allTokens), transcriptTokens,
                               previousAnchor.has_value() ? &*previousAnchor : nullptr, chunkStart,
                               targetAudio, expectedToken, localConfig);
            candidate.usedGlobalFallback = true;
            candidate.expansions = expansions + 1;
            if (!haveBest || candidate.confidence >= best.confidence) {
                best = candidate;
            }
            if (candidate.accepted) {
                acceptedResult = candidate;
                acceptedFound = true;
                best = candidate;
            }
        }
    }

    if (acceptedFound) {
        Anchor anchor = acceptedResult.candidate;
        anchor.algorithmVersion = localConfig.algorithmVersion;
        if (anchor.modelVersion.empty()) {
            anchor.modelVersion = localConfig.modelVersion;
        }
        const auto persisted = anchorStore_.addAnchor(anchor);
        if (persisted.has_value()) {
            if (chunkEnd > chunkStart) {
                coverageStore_.markRange(chunkStart, chunkEnd, CoverageStatus::Processed,
                                         localConfig.algorithmVersion, anchor.modelVersion);
            }
            acceptedResult.candidate = *persisted;
            acceptedResult.accepted = true;
            logger->info("Anchor committed: audio={:.2f}s, token={}, confidence={:.2f}, "
                         "status='{}', fallback={}",
                         persisted->audioSeconds, persisted->globalTokenIndex,
                         persisted->confidence, anchorStatusName(persisted->status),
                         acceptedResult.usedGlobalFallback);
            return acceptedResult;
        }
        AlignmentResult rejected = acceptedResult;
        rejected.accepted = false;
        rejected.reason = "monotonic_conflict";
        if (chunkEnd > chunkStart) {
            coverageStore_.markRange(chunkStart, chunkEnd, CoverageStatus::Unresolved,
                                     localConfig.algorithmVersion, anchor.modelVersion,
                                     rejected.reason);
        }
        logger->warn("Anchor rejected by monotonic validation: audio={:.2f}s", anchor.audioSeconds);
        return rejected;
    }

    if (chunkEnd > chunkStart) {
        coverageStore_.markRange(chunkStart, chunkEnd, CoverageStatus::Unresolved,
                                 localConfig.algorithmVersion, localConfig.modelVersion,
                                 best.reason.empty() ? "low_confidence" : best.reason);
    }
    if (!haveBest) {
        best.reason = best.reason.empty() ? "no_alignment" : best.reason;
    }
    best.accepted = false;
    if (best.reason == "accepted" || best.reason == "aligned") {
        best.reason = "low_confidence";
    }
    return best;
}

SyncMap SyncService::syncMap(bool includeTentative) const {
    auto all = anchorStore_.anchors(false);
    if (!includeTentative) {
        all.erase(std::remove_if(all.begin(), all.end(),
                                 [](const Anchor& anchor) {
                                     return anchor.status != AnchorStatus::Confirmed;
                                 }),
                  all.end());
    }
    return SyncMap::fromAnchors(std::move(all));
}

std::optional<TextPosition> SyncService::audioToText(double audioSeconds,
                                                     bool includeTentative) const {
    return syncMap(includeTentative).audioToText(audioSeconds);
}

std::optional<double> SyncService::textToAudio(const TextPosition& position,
                                               bool includeTentative) const {
    return syncMap(includeTentative).textToAudio(position);
}

std::optional<Anchor> SyncService::previousAnchor(double audioSeconds,
                                                  bool includeTentative) const {
    const auto all = anchorStore_.anchors(false);
    if (all.empty()) {
        return std::nullopt;
    }
    const double cutoff = audioSeconds + 1e-6;
    auto it =
        std::upper_bound(all.begin(), all.end(), cutoff, [](double value, const Anchor& anchor) {
            return value < anchor.audioSeconds;
        });
    while (it != all.begin()) {
        --it;
        if (includeTentative || it->status == AnchorStatus::Confirmed) {
            return *it;
        }
    }
    return std::nullopt;
}

double SyncService::audioDuration() const {
    auto lock = store_->lock();
    double duration = 0.0;
    try {
        store_->db() << "SELECT COALESCE(SUM(duration), 0.0) FROM files;" >> duration;
    } catch (...) {
        return 0.0;
    }
    return duration;
}
