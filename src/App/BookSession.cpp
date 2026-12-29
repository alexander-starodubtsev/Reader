#include "reader/App/BookSession.hpp"

#include "reader/Logging/logging.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace fs = std::filesystem;

namespace {

std::string normalizeDir(const std::string& bookDir) {
    std::error_code ec;
    fs::path absolute = fs::absolute(bookDir, ec);
    if (ec) {
        throw std::runtime_error("BookSession: cannot resolve '" + bookDir + "': " + ec.message());
    }
    fs::path canonical = fs::weakly_canonical(absolute, ec);
    if (!ec) {
        absolute = canonical;
    }
    std::string result = absolute.lexically_normal().string();
    while (result.size() > 1 && (result.back() == '/' || result.back() == '\\')) {
        result.pop_back();
    }
    return result;
}

} // namespace

BookSession::BookSession(const std::string& bookDir) : bookDir_(normalizeDir(bookDir)) {
    store_ = std::make_unique<BookStore>(bookDir_);
    text_ = std::make_unique<TextStore>(*store_);
    sync_ = std::make_unique<SyncService>(*store_);
}

BookSession::~BookSession() = default;

void BookSession::prepare(bool prepareAudio) {
    store_->prepare();
    if (prepareAudio && !audio_) {
        auto audio = std::make_unique<AudioFilesBase>(*store_);
        audio->prepare();
        audio_ = std::move(audio);
    }
}

const std::string& BookSession::bookDir() const { return bookDir_; }

BookStore& BookSession::store() { return *store_; }
const BookStore& BookSession::store() const { return *store_; }

AudioFilesBase* BookSession::audio() { return audio_.get(); }
const AudioFilesBase* BookSession::audio() const { return audio_.get(); }

// ===========================================================================
// Text
// ===========================================================================

TextImportResult BookSession::importTextFile(const std::string& path, const std::string& format) {
    fs::path resolved(path);
    if (resolved.is_relative()) {
        resolved = fs::path(bookDir_) / resolved;
    }
    TextImporter importer(*store_);
    const auto result = importer.importFile(resolved.string(), format);
    if (result.imported || result.unchanged) {
        notify(BookEvent{BookEventType::TextImported});
    }
    return result;
}

TextImportResult BookSession::importText(const std::string& text, const std::string& format,
                                         const std::string& sourceName) {
    TextImporter importer(*store_);
    const auto result = importer.importText(text, format, sourceName);
    if (result.imported || result.unchanged) {
        notify(BookEvent{BookEventType::TextImported});
    }
    return result;
}

bool BookSession::hasText() const { return text_->hasDocument(); }

std::optional<TextDocument> BookSession::document() const { return text_->document(); }

std::string BookSession::displayText() const { return text_->displayText(); }

std::vector<TextNode> BookSession::nodes() const { return text_->nodes(); }

std::optional<TextNode> BookSession::node(int64_t nodeId) const { return text_->node(nodeId); }

std::vector<TextToken> BookSession::tokensInRange(int64_t globalStart, int64_t globalEnd) const {
    return text_->tokensInRange(globalStart, globalEnd);
}

std::vector<TextToken> BookSession::tokensForNode(int64_t nodeId) const {
    return text_->tokensForNode(nodeId);
}

std::optional<TextToken> BookSession::tokenAtDisplayOffset(size_t byteOffset) const {
    return text_->tokenAtDisplayOffset(byteOffset);
}

SearchResult BookSession::search(const std::string& query, const SearchOptions& options) const {
    return text_->search(query, options);
}

// ===========================================================================
// Sync
// ===========================================================================

SyncService& BookSession::sync() { return *sync_; }
const SyncService& BookSession::sync() const { return *sync_; }

SyncMap BookSession::syncMap(bool includeTentative) const {
    return sync_->syncMap(includeTentative);
}

std::optional<TextPosition> BookSession::audioToText(double audioSeconds,
                                                     bool includeTentative) const {
    return sync_->audioToText(audioSeconds, includeTentative);
}

std::optional<double> BookSession::textToAudio(const TextPosition& position,
                                               bool includeTentative) const {
    return sync_->textToAudio(position, includeTentative);
}

double BookSession::audioDuration() const { return sync_->audioDuration(); }

// ===========================================================================
// Positions
// ===========================================================================

void BookSession::saveTextPosition(const TextPosition& position) {
    std::ostringstream value;
    value << position.nodeId << '|' << position.tokenIndex << '|' << position.globalTokenIndex
          << '|' << position.charOffset;
    {
        const std::string key = kKeyTextPosition;
        auto lock = store_->lock();
        store_->db() << "INSERT OR REPLACE INTO book_meta(key, value) VALUES(?, ?);" << key
                     << value.str();
    }
    notify(BookEvent{BookEventType::PositionChanged});
}

std::optional<TextPosition> BookSession::loadTextPosition() const {
    std::string value;
    bool found = false;
    {
        const std::string key = kKeyTextPosition;
        auto lock = store_->lock();
        store_->db() << "SELECT value FROM book_meta WHERE key = ?;" << key >>
            [&](std::string stored) {
                value = std::move(stored);
                found = true;
            };
    }
    if (!found) {
        return std::nullopt;
    }

    std::istringstream stream(value);
    std::string part;
    try {
        TextPosition position;
        if (!std::getline(stream, part, '|')) {
            return std::nullopt;
        }
        position.nodeId = std::stoll(part);
        if (!std::getline(stream, part, '|')) {
            return std::nullopt;
        }
        position.tokenIndex = std::stoi(part);
        if (!std::getline(stream, part, '|')) {
            return std::nullopt;
        }
        position.globalTokenIndex = std::stoll(part);
        if (!std::getline(stream, part, '|')) {
            return std::nullopt;
        }
        position.charOffset = static_cast<size_t>(std::stoull(part));
        return position;
    } catch (...) {
        return std::nullopt;
    }
}

void BookSession::saveAudioPosition(double seconds) {
    {
        const std::string key = std::string("position:") + kKeyListen;
        auto lock = store_->lock();
        store_->db() << "INSERT OR REPLACE INTO book_meta(key, value) VALUES(?, ?);" << key
                     << std::to_string(seconds);
    }
    notify(BookEvent{BookEventType::PositionChanged});
}

double BookSession::loadAudioPosition() const {
    std::string value;
    bool found = false;
    {
        const std::string key = std::string("position:") + kKeyListen;
        auto lock = store_->lock();
        store_->db() << "SELECT value FROM book_meta WHERE key = ?;" << key >>
            [&](std::string stored) {
                value = std::move(stored);
                found = true;
            };
    }
    if (!found) {
        return 0.0;
    }
    try {
        return std::stod(value);
    } catch (...) {
        return 0.0;
    }
}

// ===========================================================================
// Language
// ===========================================================================

namespace {

std::string loadBookMeta(BookStore& store, const char* key) {
    std::string value;
    {
        const std::string keyStr = key;
        auto lock = store.lock();
        store.db() << "SELECT value FROM book_meta WHERE key = ?;" << keyStr >>
            [&](std::string stored) { value = std::move(stored); };
    }
    return value;
}

void saveBookMeta(BookStore& store, const char* key, const std::string& value) {
    const std::string keyStr = key;
    auto lock = store.lock();
    store.db() << "INSERT OR REPLACE INTO book_meta(key, value) VALUES(?, ?);" << keyStr << value;
}

} // namespace

std::string BookSession::loadLanguage() const { return loadBookMeta(*store_, kKeyLanguage); }

std::string BookSession::loadLanguageSource() const {
    return loadBookMeta(*store_, kKeyLanguageSource);
}

void BookSession::saveLanguage(const std::string& language, const std::string& source) {
    if (language.empty()) {
        saveBookMeta(*store_, kKeyLanguage, "");
        saveBookMeta(*store_, kKeyLanguageSource, "");
        return;
    }
    saveBookMeta(*store_, kKeyLanguage, language);
    saveBookMeta(*store_, kKeyLanguageSource, source);
}

// ===========================================================================
// Events
// ===========================================================================

int BookSession::subscribe(Listener listener) {
    if (!listener) {
        return 0;
    }
    std::lock_guard<std::mutex> lock(listenerMutex_);
    const int id = nextListenerId_++;
    listeners_.emplace(id, std::move(listener));
    return id;
}

void BookSession::unsubscribe(int listenerId) {
    std::lock_guard<std::mutex> lock(listenerMutex_);
    listeners_.erase(listenerId);
}

void BookSession::notify(const BookEvent& event) {
    std::vector<Listener> snapshot;
    {
        std::lock_guard<std::mutex> lock(listenerMutex_);
        snapshot.reserve(listeners_.size());
        for (const auto& [id, listener] : listeners_) {
            (void)id;
            snapshot.push_back(listener);
        }
    }
    for (const auto& listener : snapshot) {
        try {
            listener(event);
        } catch (const std::exception& e) {
            try {
                Logging::Get()->warn("BookSession listener threw: {}", e.what());
            } catch (...) { // NOLINT(bugprone-empty-catch)
            }
        } catch (...) { // NOLINT(bugprone-empty-catch)
        }
    }
}
