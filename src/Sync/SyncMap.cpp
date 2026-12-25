#include "reader/Sync/SyncMap.hpp"
#include "reader/Sync/Transcript.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

std::string anchorStatusName(AnchorStatus status) {
    switch (status) {
    case AnchorStatus::Tentative:
        return "tentative";
    case AnchorStatus::Confirmed:
        return "confirmed";
    case AnchorStatus::Rejected:
        return "rejected";
    }
    return "tentative";
}

AnchorStatus anchorStatusFromName(const std::string& name) {
    if (name == "confirmed") {
        return AnchorStatus::Confirmed;
    }
    if (name == "rejected") {
        return AnchorStatus::Rejected;
    }
    return AnchorStatus::Tentative;
}

bool textPositionLess(const TextPosition& lhs, const TextPosition& rhs) {
    if (lhs.globalTokenIndex != rhs.globalTokenIndex) {
        return lhs.globalTokenIndex < rhs.globalTokenIndex;
    }
    return lhs.charOffset < rhs.charOffset;
}

bool textPositionEqual(const TextPosition& lhs, const TextPosition& rhs) {
    return lhs.globalTokenIndex == rhs.globalTokenIndex && lhs.charOffset == rhs.charOffset;
}

std::string TranscriptResult::fullText() const {
    std::string out;
    for (const auto& segment : segments) {
        out += segment.text;
    }
    return out;
}

SyncMap::SyncMap(std::vector<Anchor> anchors) { *this = fromAnchors(std::move(anchors)); }

SyncMap SyncMap::fromAnchors(std::vector<Anchor> anchors) {
    SyncMap map;
    std::vector<Anchor> filtered;
    filtered.reserve(anchors.size());
    for (auto& anchor : anchors) {
        if (anchor.status == AnchorStatus::Rejected) {
            continue;
        }
        if (!std::isfinite(anchor.audioSeconds) || anchor.audioSeconds < 0.0) {
            continue;
        }
        if (anchor.globalTokenIndex < 0) {
            continue;
        }
        filtered.push_back(std::move(anchor));
    }
    std::sort(filtered.begin(), filtered.end(), [](const Anchor& lhs, const Anchor& rhs) {
        if (lhs.audioSeconds != rhs.audioSeconds) {
            return lhs.audioSeconds < rhs.audioSeconds;
        }
        return textPositionLess(lhs.textPosition(), rhs.textPosition());
    });

    std::vector<Anchor> kept;
    for (auto& anchor : filtered) {
        if (!kept.empty()) {
            const Anchor& prev = kept.back();
            if (!(prev.audioSeconds < anchor.audioSeconds)) {
                continue;
            }
            if (!textPositionLess(prev.textPosition(), anchor.textPosition())) {
                continue;
            }
        }
        kept.push_back(std::move(anchor));
    }
    map.anchors_ = std::move(kept);
    return map;
}

bool SyncMap::empty() const { return anchors_.empty(); }
size_t SyncMap::size() const { return anchors_.size(); }
const std::vector<Anchor>& SyncMap::anchors() const { return anchors_; }

std::optional<TextPosition> SyncMap::audioToText(double audioSeconds) const {
    if (anchors_.empty()) {
        return std::nullopt;
    }
    if (anchors_.size() == 1 || audioSeconds <= anchors_.front().audioSeconds) {
        return anchors_.front().textPosition();
    }
    if (audioSeconds >= anchors_.back().audioSeconds) {
        return anchors_.back().textPosition();
    }
    auto it = std::upper_bound(
        anchors_.begin(), anchors_.end(), audioSeconds,
        [](double value, const Anchor& anchor) { return value < anchor.audioSeconds; });
    const Anchor& hi = *it;
    const Anchor& lo = *(it - 1);
    if (audioSeconds == hi.audioSeconds) {
        return hi.textPosition();
    }
    const double span = hi.audioSeconds - lo.audioSeconds;
    if (span <= 0.0) {
        return lo.textPosition();
    }
    const double fraction = std::clamp((audioSeconds - lo.audioSeconds) / span, 0.0, 1.0);
    const double global = static_cast<double>(lo.globalTokenIndex) +
                          fraction * static_cast<double>(hi.globalTokenIndex - lo.globalTokenIndex);
    const double charOffset =
        static_cast<double>(lo.charOffset) +
        fraction * (static_cast<double>(hi.charOffset) - static_cast<double>(lo.charOffset));
    TextPosition position = lo.textPosition();
    position.globalTokenIndex = static_cast<int64_t>(std::llround(global));
    position.charOffset = static_cast<size_t>(std::max<long long>(0, std::llround(charOffset)));
    return position;
}

std::optional<double> SyncMap::textToAudio(const TextPosition& position) const {
    if (anchors_.empty()) {
        return std::nullopt;
    }
    const TextPosition first = anchors_.front().textPosition();
    const TextPosition last = anchors_.back().textPosition();
    if (textPositionLess(position, first) || textPositionLess(last, position)) {
        return std::nullopt;
    }
    if (textPositionEqual(position, first)) {
        return anchors_.front().audioSeconds;
    }
    if (textPositionEqual(position, last)) {
        return anchors_.back().audioSeconds;
    }
    for (const auto& anchor : anchors_) {
        if (textPositionEqual(anchor.textPosition(), position)) {
            return anchor.audioSeconds;
        }
    }

    auto it = std::upper_bound(anchors_.begin(), anchors_.end(), position,
                               [](const TextPosition& value, const Anchor& anchor) {
                                   return textPositionLess(value, anchor.textPosition());
                               });
    if (it == anchors_.begin() || it == anchors_.end()) {
        return std::nullopt;
    }
    const Anchor& hi = *it;
    const Anchor& lo = *(it - 1);
    double fraction = 0.0;
    if (hi.globalTokenIndex != lo.globalTokenIndex) {
        fraction = static_cast<double>(position.globalTokenIndex - lo.globalTokenIndex) /
                   static_cast<double>(hi.globalTokenIndex - lo.globalTokenIndex);
    } else if (hi.charOffset > lo.charOffset) {
        fraction = static_cast<double>(position.charOffset - lo.charOffset) /
                   static_cast<double>(hi.charOffset - lo.charOffset);
    }
    fraction = std::clamp(fraction, 0.0, 1.0);
    return lo.audioSeconds + fraction * (hi.audioSeconds - lo.audioSeconds);
}

std::optional<double> SyncMap::textToAudio(int64_t globalTokenIndex, size_t charOffset) const {
    return textToAudio(TextPosition{-1, -1, globalTokenIndex, charOffset});
}

std::optional<std::pair<Anchor, Anchor>> SyncMap::audioInterval(double audioSeconds) const {
    if (anchors_.size() < 2) {
        return std::nullopt;
    }
    if (audioSeconds < anchors_.front().audioSeconds ||
        audioSeconds > anchors_.back().audioSeconds) {
        return std::nullopt;
    }
    auto it = std::upper_bound(
        anchors_.begin(), anchors_.end(), audioSeconds,
        [](double value, const Anchor& anchor) { return value < anchor.audioSeconds; });
    if (it == anchors_.begin()) {
        return std::make_pair(anchors_.front(), anchors_[1]);
    }
    if (it == anchors_.end()) {
        return std::make_pair(anchors_[anchors_.size() - 2], anchors_.back());
    }
    return std::make_pair(*(it - 1), *it);
}

bool SyncMap::isMonotonic() const {
    for (size_t i = 1; i < anchors_.size(); ++i) {
        if (!(anchors_[i - 1].audioSeconds < anchors_[i].audioSeconds)) {
            return false;
        }
        if (!textPositionLess(anchors_[i - 1].textPosition(), anchors_[i].textPosition())) {
            return false;
        }
    }
    return true;
}
