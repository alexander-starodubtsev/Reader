#include "reader/Sync/SyncStore.hpp"

#include "reader/Logging/logging.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

int64_t currentUnixSeconds() {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::string coverageStatusName(CoverageStatus status) {
    switch (status) {
    case CoverageStatus::Processed:
        return "processed";
    case CoverageStatus::Failed:
        return "failed";
    case CoverageStatus::Unresolved:
        return "unresolved";
    }
    return "unresolved";
}

CoverageStatus coverageStatusFromName(const std::string& name) {
    if (name == "processed") {
        return CoverageStatus::Processed;
    }
    if (name == "failed") {
        return CoverageStatus::Failed;
    }
    return CoverageStatus::Unresolved;
}

// ===========================================================================
// AnchorStore
// ===========================================================================

AnchorStore::AnchorStore(BookStore& store) : store_(&store) {}

namespace {

Anchor readAnchorRow(int64_t id, double audioSeconds, int64_t nodeId, int tokenIndex,
                     int64_t globalTokenIndex, int64_t charOffset, double confidence,
                     const std::string& status, int algorithmVersion, std::string modelVersion,
                     int64_t createdAt, int64_t updatedAt) {
    Anchor anchor;
    anchor.id = id;
    anchor.audioSeconds = audioSeconds;
    anchor.nodeId = nodeId;
    anchor.tokenIndex = tokenIndex;
    anchor.globalTokenIndex = globalTokenIndex;
    anchor.charOffset = static_cast<size_t>(std::max<int64_t>(0, charOffset));
    anchor.confidence = confidence;
    anchor.status = anchorStatusFromName(status);
    anchor.algorithmVersion = algorithmVersion;
    anchor.modelVersion = std::move(modelVersion);
    anchor.createdAt = createdAt;
    anchor.updatedAt = updatedAt;
    return anchor;
}

std::vector<Anchor> loadAnchors(sqlite::database& db, const std::string& whereClause) {
    std::vector<Anchor> out;
    db << ("SELECT id, audio_seconds, node_id, token_index, global_token_index, char_offset, "
           "confidence, status, algorithm_version, model_version, created_at, updated_at "
           "FROM anchors " +
           whereClause + " ORDER BY audio_seconds, id;") >>
        [&](int64_t id, double audioSeconds, int64_t nodeId, int tokenIndex,
            int64_t globalTokenIndex, int64_t charOffset, double confidence,
            const std::string& status, int algorithmVersion, std::string modelVersion,
            int64_t createdAt, int64_t updatedAt) {
            out.push_back(readAnchorRow(id, audioSeconds, nodeId, tokenIndex, globalTokenIndex,
                                        charOffset, confidence, status, algorithmVersion,
                                        std::move(modelVersion), createdAt, updatedAt));
        };
    return out;
}

} // namespace

std::optional<Anchor> AnchorStore::addAnchor(Anchor anchor) {
    auto logger = Logging::Get();

    if (!std::isfinite(anchor.audioSeconds) || anchor.audioSeconds < 0.0) {
        logger->warn("Rejected anchor with invalid audio time: {}", anchor.audioSeconds);
        return std::nullopt;
    }
    if (anchor.globalTokenIndex < 0 || !std::isfinite(anchor.confidence) ||
        anchor.confidence < 0.0 || anchor.confidence > 1.0) {
        logger->warn("Rejected anchor with invalid text position/confidence");
        return std::nullopt;
    }
    if (anchor.status == AnchorStatus::Rejected) {
        return std::nullopt;
    }

    auto lock = store_->lock();
    auto& db = store_->db();

    auto active = loadAnchors(db, "WHERE status != 'rejected'");

    constexpr double kEpsilon = 1e-6;
    const Anchor* sameAudio = nullptr;
    const Anchor* prev = nullptr;
    const Anchor* next = nullptr;
    for (const auto& existing : active) {
        if (std::fabs(existing.audioSeconds - anchor.audioSeconds) <= kEpsilon) {
            sameAudio = &existing;
        } else if (existing.audioSeconds < anchor.audioSeconds - kEpsilon) {
            prev = &existing;
        } else if (existing.audioSeconds > anchor.audioSeconds + kEpsilon) {
            if (next == nullptr) {
                next = &existing;
            }
        }
    }

    if (sameAudio != nullptr && anchor.confidence + 1e-12 < sameAudio->confidence) {
        logger->debug("Rejected lower-confidence anchor replacement at t={}", anchor.audioSeconds);
        return std::nullopt;
    }

    const TextPosition candidatePos = anchor.textPosition();
    if (prev != nullptr && !textPositionLess(prev->textPosition(), candidatePos)) {
        logger->debug("Rejected non-monotonic anchor at t={}: text position not after previous",
                      anchor.audioSeconds);
        return std::nullopt;
    }
    if (next != nullptr && !textPositionLess(candidatePos, next->textPosition())) {
        logger->debug("Rejected non-monotonic anchor at t={}: text position not before next",
                      anchor.audioSeconds);
        return std::nullopt;
    }

    const int64_t now = currentUnixSeconds();
    if (anchor.createdAt == 0) {
        anchor.createdAt = now;
    }
    anchor.updatedAt = now;

    const std::string statusText = anchorStatusName(anchor.status);
    if (sameAudio != nullptr) {
        anchor.id = sameAudio->id;
        anchor.createdAt = sameAudio->createdAt;
        db << "UPDATE anchors SET audio_seconds=?, node_id=?, token_index=?, global_token_index=?, "
              "char_offset=?, confidence=?, status=?, algorithm_version=?, model_version=?, "
              "updated_at=? WHERE id=?;"
           << anchor.audioSeconds << anchor.nodeId << anchor.tokenIndex << anchor.globalTokenIndex
           << static_cast<int64_t>(anchor.charOffset) << anchor.confidence << statusText
           << anchor.algorithmVersion << anchor.modelVersion << anchor.updatedAt << anchor.id;
    } else {
        db << "INSERT INTO anchors(audio_seconds, node_id, token_index, global_token_index, "
              "char_offset, confidence, status, algorithm_version, model_version, created_at, "
              "updated_at) VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);"
           << anchor.audioSeconds << anchor.nodeId << anchor.tokenIndex << anchor.globalTokenIndex
           << static_cast<int64_t>(anchor.charOffset) << anchor.confidence << statusText
           << anchor.algorithmVersion << anchor.modelVersion << anchor.createdAt
           << anchor.updatedAt;
        anchor.id = static_cast<int64_t>(db.last_insert_rowid());
    }
    return anchor;
}

std::vector<Anchor> AnchorStore::anchors(bool includeRejected) const {
    auto lock = store_->lock();
    return loadAnchors(store_->db(), includeRejected ? "" : "WHERE status != 'rejected'");
}

std::vector<Anchor> AnchorStore::anchorsWithStatus(AnchorStatus status) const {
    auto lock = store_->lock();
    auto& db = store_->db();
    std::vector<Anchor> out;
    const std::string statusText = anchorStatusName(status);
    db << "SELECT id, audio_seconds, node_id, token_index, global_token_index, char_offset, "
          "confidence, status, algorithm_version, model_version, created_at, updated_at "
          "FROM anchors WHERE status = ? ORDER BY audio_seconds, id;"
       << statusText >>
        [&](int64_t id, double audioSeconds, int64_t nodeId, int tokenIndex,
            int64_t globalTokenIndex, int64_t charOffset, double confidence, const std::string& st,
            int algorithmVersion, std::string modelVersion, int64_t createdAt, int64_t updatedAt) {
            out.push_back(readAnchorRow(id, audioSeconds, nodeId, tokenIndex, globalTokenIndex,
                                        charOffset, confidence, st, algorithmVersion,
                                        std::move(modelVersion), createdAt, updatedAt));
        };
    return out;
}

std::optional<Anchor> AnchorStore::nearestAnchor(double audioSeconds, bool includeRejected) const {
    auto lock = store_->lock();
    auto& db = store_->db();
    std::optional<Anchor> result;
    const std::string sql =
        std::string("SELECT id, audio_seconds, node_id, token_index, global_token_index, "
                    "char_offset, confidence, status, algorithm_version, model_version, "
                    "created_at, updated_at FROM anchors ") +
        (includeRejected ? "" : "WHERE status != 'rejected' ") +
        "ORDER BY ABS(audio_seconds - ?) LIMIT 1;";
    db << sql << audioSeconds >>
        [&](int64_t id, double a, int64_t nodeId, int tokenIndex, int64_t globalTokenIndex,
            int64_t charOffset, double confidence, const std::string& status, int algorithmVersion,
            std::string modelVersion, int64_t createdAt, int64_t updatedAt) {
            result = readAnchorRow(id, a, nodeId, tokenIndex, globalTokenIndex, charOffset,
                                   confidence, status, algorithmVersion, std::move(modelVersion),
                                   createdAt, updatedAt);
        };
    return result;
}

void AnchorStore::clear() {
    auto lock = store_->lock();
    store_->db() << "DELETE FROM anchors;";
}

int64_t AnchorStore::count() const {
    auto lock = store_->lock();
    int64_t value = 0;
    store_->db() << "SELECT COUNT(*) FROM anchors WHERE status != 'rejected';" >> value;
    return value;
}

// ===========================================================================
// TranscriptStore
// ===========================================================================

TranscriptStore::TranscriptStore(BookStore& store) : store_(&store) {}

std::string TranscriptStore::cacheKey(const TranscriptCacheKey& key) {
    // Deliberately excludes chunk times so identical audio content is reused.
    return key.contentHash + "|" + key.model + "|" + key.language + "|" + key.optionsHash;
}

void TranscriptStore::put(const TranscriptCacheKey& key, const TranscriptResult& result) {
    auto lock = store_->lock();
    auto& db = store_->db();
    const std::string cacheKeyValue = cacheKey(key);
    // Times are stored relative to the chunk start so the same audio content
    // can be reused when placed at a different book timestamp.
    const double baseStart = result.chunkStartSeconds;
    const double duration = std::max(0.0, result.chunkEndSeconds - result.chunkStartSeconds);

    store_->beginWrite();
    try {
        db << "DELETE FROM transcripts WHERE cache_key = ?;" << cacheKeyValue;
        db << "INSERT INTO transcripts(cache_key, content_hash, model, language, options_hash, "
              "chunk_start_seconds, chunk_end_seconds, no_speech, full_text, created_at) "
              "VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?);"
           << cacheKeyValue << key.contentHash << key.model << key.language << key.optionsHash
           << 0.0 << duration << (result.noSpeech ? 1 : 0) << result.fullText()
           << currentUnixSeconds();
        const int64_t transcriptId = static_cast<int64_t>(db.last_insert_rowid());

        for (size_t s = 0; s < result.segments.size(); ++s) {
            const auto& segment = result.segments[s];
            db << "INSERT INTO transcript_segments(transcript_id, segment_index, start_seconds, "
                  "end_seconds, text) VALUES(?, ?, ?, ?, ?);"
               << transcriptId << static_cast<int>(s) << (segment.startSeconds - baseStart)
               << (segment.endSeconds - baseStart) << segment.text;
            const int64_t segmentId = static_cast<int64_t>(db.last_insert_rowid());
            for (size_t w = 0; w < segment.words.size(); ++w) {
                const auto& word = segment.words[w];
                db << "INSERT INTO transcript_words(segment_id, word_index, start_seconds, "
                      "end_seconds, text, confidence) VALUES(?, ?, ?, ?, ?, ?);"
                   << segmentId << static_cast<int>(w) << (word.startSeconds - baseStart)
                   << (word.endSeconds - baseStart) << word.text << word.confidence;
            }
        }
        store_->commit();
    } catch (...) {
        store_->rollback();
        throw;
    }
}

std::optional<TranscriptResult> TranscriptStore::get(const TranscriptCacheKey& key) const {
    auto lock = store_->lock();
    auto& db = store_->db();
    const std::string cacheKeyValue = cacheKey(key);

    std::optional<TranscriptResult> result;
    int64_t transcriptId = -1;
    double storedStart = 0.0;
    double storedEnd = 0.0;
    db << "SELECT id, chunk_start_seconds, chunk_end_seconds, no_speech, language FROM transcripts "
          "WHERE cache_key = ?;"
       << cacheKeyValue >>
        [&](int64_t id, double chunkStart, double chunkEnd, int noSpeech, std::string language) {
            transcriptId = id;
            storedStart = chunkStart;
            storedEnd = chunkEnd;
            TranscriptResult loaded;
            loaded.language = std::move(language);
            loaded.model = key.model;
            loaded.chunkStartSeconds = key.chunkStartSeconds;
            loaded.chunkEndSeconds = key.chunkStartSeconds + std::max(0.0, storedEnd - storedStart);
            loaded.noSpeech = noSpeech != 0;
            result = std::move(loaded);
        };
    if (!result.has_value()) {
        return std::nullopt;
    }

    const double offset = key.chunkStartSeconds;
    db << "SELECT id, segment_index, start_seconds, end_seconds, text FROM transcript_segments "
          "WHERE transcript_id = ? ORDER BY segment_index;"
       << transcriptId >>
        [&](int64_t segmentId, int segmentIndex, double startSeconds, double endSeconds,
            std::string text) {
            (void)segmentIndex;
            TranscriptSegment segment;
            segment.startSeconds = startSeconds + offset;
            segment.endSeconds = endSeconds + offset;
            segment.text = std::move(text);
            db << "SELECT word_index, start_seconds, end_seconds, text, confidence "
                  "FROM transcript_words WHERE segment_id = ? ORDER BY word_index;"
               << segmentId >>
                [&](int wordIndex, double wordStart, double wordEnd, std::string wordText,
                    double confidence) {
                    (void)wordIndex;
                    TranscriptWord word;
                    word.startSeconds = wordStart + offset;
                    word.endSeconds = wordEnd + offset;
                    word.text = std::move(wordText);
                    word.confidence = confidence;
                    segment.words.push_back(std::move(word));
                };
            result->segments.push_back(std::move(segment));
        };
    return result;
}

bool TranscriptStore::contains(const TranscriptCacheKey& key) const {
    auto lock = store_->lock();
    bool found = false;
    store_->db() << "SELECT 1 FROM transcripts WHERE cache_key = ? LIMIT 1;" << cacheKey(key) >>
        [&](int) { found = true; };
    return found;
}

void TranscriptStore::remove(const TranscriptCacheKey& key) {
    auto lock = store_->lock();
    store_->db() << "DELETE FROM transcripts WHERE cache_key = ?;" << cacheKey(key);
}

void TranscriptStore::clear() {
    auto lock = store_->lock();
    store_->db() << "DELETE FROM transcripts;";
}

// ===========================================================================
// CoverageStore
// ===========================================================================

CoverageStore::CoverageStore(BookStore& store) : store_(&store) {}

void CoverageStore::markRange(double startSeconds, double endSeconds, CoverageStatus status,
                              int algorithmVersion, const std::string& modelVersion,
                              const std::string& error) {
    auto lock = store_->lock();
    auto& db = store_->db();
    const std::string statusText = coverageStatusName(status);
    const int64_t now = currentUnixSeconds();
    db << "INSERT INTO coverage(range_start, range_end, status, algorithm_version, "
          "model_version, retry_count, error, updated_at) VALUES(?, ?, ?, ?, ?, 0, ?, ?) "
          "ON CONFLICT(range_start, range_end) DO UPDATE SET "
          "status=excluded.status, algorithm_version=excluded.algorithm_version, "
          "model_version=excluded.model_version, error=excluded.error, "
          "updated_at=excluded.updated_at, "
          "retry_count=CASE WHEN excluded.status IN ('failed','unresolved') "
          "THEN coverage.retry_count + 1 ELSE coverage.retry_count END;"
       << startSeconds << endSeconds << statusText << algorithmVersion << modelVersion << error
       << now;
}

std::vector<CoverageRange> CoverageStore::ranges() const {
    auto lock = store_->lock();
    auto& db = store_->db();
    std::vector<CoverageRange> out;
    db << "SELECT id, range_start, range_end, status, algorithm_version, model_version, "
          "retry_count, error, updated_at FROM coverage ORDER BY range_start, range_end;" >>
        [&](int64_t id, double startSeconds, double endSeconds, const std::string& status,
            int algorithmVersion, std::string modelVersion, int retryCount, std::string error,
            int64_t updatedAt) {
            CoverageRange range;
            range.id = id;
            range.startSeconds = startSeconds;
            range.endSeconds = endSeconds;
            range.status = coverageStatusFromName(status);
            range.algorithmVersion = algorithmVersion;
            range.modelVersion = std::move(modelVersion);
            range.retryCount = retryCount;
            range.error = std::move(error);
            range.updatedAt = updatedAt;
            out.push_back(std::move(range));
        };
    return out;
}

bool CoverageStore::isCovered(double startSeconds, double endSeconds, int algorithmVersion) const {
    auto lock = store_->lock();
    bool found = false;
    store_->db() << "SELECT 1 FROM coverage WHERE status = 'processed' AND algorithm_version = ? "
                    "AND range_start <= ? AND range_end >= ? LIMIT 1;"
                 << algorithmVersion << startSeconds << endSeconds >>
        [&](int) { found = true; };
    return found;
}

std::vector<std::pair<double, double>> CoverageStore::missingRanges(double durationSeconds,
                                                                    double chunkSeconds,
                                                                    int algorithmVersion) const {
    std::vector<std::pair<double, double>> missing;
    if (durationSeconds <= 0.0 || chunkSeconds <= 0.0) {
        return missing;
    }
    const auto allRanges = ranges();
    auto covers = [&](double start, double end) {
        return std::ranges::any_of(allRanges, [&](const auto& range) {
            return range.status == CoverageStatus::Processed &&
                   range.algorithmVersion == algorithmVersion &&
                   range.startSeconds <= start + 1e-9 && range.endSeconds >= end - 1e-9;
        });
    };
    for (double start = 0.0; start < durationSeconds - 1e-9; start += chunkSeconds) {
        const double end = std::min(durationSeconds, start + chunkSeconds);
        if (!covers(start, end)) {
            missing.emplace_back(start, end);
        }
    }
    return missing;
}

void CoverageStore::clear() {
    auto lock = store_->lock();
    store_->db() << "DELETE FROM coverage;";
}

std::string CoverageStore::state(const std::string& key) const {
    auto lock = store_->lock();
    std::string value;
    store_->db() << "SELECT value FROM processing_state WHERE key = ?;" << key >>
        [&](std::string stored) { value = std::move(stored); };
    return value;
}

void CoverageStore::setState(const std::string& key, const std::string& value) {
    auto lock = store_->lock();
    store_->db() << "INSERT INTO processing_state(key, value) VALUES(?, ?) "
                    "ON CONFLICT(key) DO UPDATE SET value=excluded.value;"
                 << key << value;
}
