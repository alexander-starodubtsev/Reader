#include "Common/BookStoreTestFixture.hpp"

#include "reader/App/BookSession.hpp"
#include "reader/Audio/AudioFilesBase.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <vector>

namespace fs = std::filesystem;

class BookSessionTest : public BookStoreTestFixture {
  protected:
    fs::path bookDir;

    void SetUp() override {
        BookStoreTestFixture::SetUp();
        bookDir = tempDir / "book";
        fs::create_directories(bookDir);
    }
};

TEST_F(BookSessionTest, ImportsSearchesAndPersistsTextAndPosition) {
    std::vector<BookEventType> events;
    std::mutex eventsMutex;
    TextPosition saved;

    {
        BookSession session(bookDir.string());
        session.prepare(false);
        EXPECT_FALSE(session.hasText());
        EXPECT_TRUE(session.displayText().empty());
        EXPECT_FALSE(session.document().has_value());

        const int listener = session.subscribe([&](const BookEvent& event) {
            std::lock_guard<std::mutex> lock(eventsMutex);
            events.push_back(event.type);
        });
        ASSERT_GT(listener, 0);

        const auto imported =
            session.importText("Alpha bravo charlie. Delta echo foxtrot.", "txt", "book.txt");
        EXPECT_TRUE(imported.imported);
        EXPECT_GT(imported.tokenCount, 0);
        EXPECT_TRUE(session.hasText());
        EXPECT_FALSE(session.displayText().empty());

        const auto doc = session.document();
        ASSERT_TRUE(doc.has_value());
        EXPECT_EQ(doc.value().tokenCount, imported.tokenCount);

        const auto hits = session.search("charlie");
        ASSERT_EQ(hits.hits.size(), 1U);
        EXPECT_NE(hits.hits[0].snippet.find("charlie"), std::string::npos);

        const auto prefix = session.search("del", SearchOptions{.prefixLast = true});
        EXPECT_FALSE(prefix.hits.empty());

        const auto nodes = session.nodes();
        ASSERT_FALSE(nodes.empty());
        const auto tokens = session.tokensInRange(0, 3);
        EXPECT_EQ(tokens.size(), 3U);
        ASSERT_FALSE(tokens.empty());
        ASSERT_FALSE(session.tokensForNode(tokens.front().nodeId).empty());

        saved.nodeId = tokens.front().nodeId;
        saved.tokenIndex = 1;
        saved.globalTokenIndex = 1;
        saved.charOffset = 6;
        session.saveTextPosition(saved);
        session.saveAudioPosition(42.5);
        session.notify(BookEvent{BookEventType::SyncMapChanged});

        session.unsubscribe(listener);
        session.notify(BookEvent{BookEventType::PositionChanged});
    }

    {
        BookSession reopened(bookDir.string());
        reopened.prepare(false);
        EXPECT_TRUE(reopened.hasText());
        EXPECT_FALSE(reopened.search("bravo").hits.empty());

        const auto position = reopened.loadTextPosition();
        ASSERT_TRUE(position.has_value());
        EXPECT_EQ(position.value().nodeId, saved.nodeId);
        EXPECT_EQ(position.value().tokenIndex, saved.tokenIndex);
        EXPECT_EQ(position.value().globalTokenIndex, saved.globalTokenIndex);
        EXPECT_EQ(position.value().charOffset, saved.charOffset);
        EXPECT_DOUBLE_EQ(reopened.loadAudioPosition(), 42.5);

        // Audio position key is compatible with AudioFilesBase::loadPosition.
        AudioFilesBase audio(bookDir.string());
        audio.prepare();
        EXPECT_DOUBLE_EQ(audio.loadPosition(AudioFilesBase::kKeyListen), 42.5);
    }

    // Listener saw import, save position x2, explicit sync event; unsubscribe worked.
    ASSERT_FALSE(events.empty());
    EXPECT_EQ(events[0], BookEventType::TextImported);
    EXPECT_GE(std::count(events.begin(), events.end(), BookEventType::PositionChanged), 2);
    EXPECT_EQ(std::count(events.begin(), events.end(), BookEventType::SyncMapChanged), 1);
}

TEST_F(BookSessionTest, ImportsTextFromFileRelativeToBookDirectory) {
    {
        std::ofstream out(bookDir / "story.txt");
        out << "One two three. Four five six.";
    }

    BookSession session(bookDir.string());
    session.prepare(false);

    const auto result = session.importTextFile("story.txt");
    EXPECT_TRUE(result.imported);
    EXPECT_GE(result.tokenCount, 6);

    // Re-importing unchanged content is a no-op.
    const auto again = session.importTextFile("story.txt");
    EXPECT_FALSE(again.imported);
    EXPECT_TRUE(again.unchanged);
}

TEST_F(BookSessionTest, ExposesSyncMapForOpenBook) {
    BookSession session(bookDir.string());
    session.prepare(false);
    ASSERT_TRUE(session.importText("Alpha bravo charlie. Delta echo foxtrot.", "txt").imported);
    const auto tokens = session.tokensInRange(0, 2);
    ASSERT_EQ(tokens.size(), 2U);

    Anchor anchor;
    anchor.audioSeconds = 12.0;
    anchor.nodeId = tokens[1].nodeId;
    anchor.tokenIndex = tokens[1].tokenIndex;
    anchor.globalTokenIndex = tokens[1].globalIndex;
    anchor.charOffset = tokens[1].displayStart;
    anchor.confidence = 0.9;
    anchor.status = AnchorStatus::Confirmed;
    const auto stored = session.sync().anchors().addAnchor(anchor);
    ASSERT_TRUE(stored.has_value());

    const auto position = session.audioToText(12.0);
    ASSERT_TRUE(position.has_value());
    EXPECT_EQ(position.value().globalTokenIndex, tokens[1].globalIndex);
    const auto audio = session.textToAudio(position.value());
    ASSERT_TRUE(audio.has_value());
    EXPECT_DOUBLE_EQ(audio.value(), 12.0);
    EXPECT_EQ(session.syncMap().size(), 1U);
}

TEST_F(BookSessionTest, InvalidSavedPositionIsIgnored) {
    BookSession session(bookDir.string());
    session.prepare(false);
    {
        auto lock = session.store().lock();
        const std::string key = BookSession::kKeyTextPosition;
        session.store().db() << "INSERT OR REPLACE INTO book_meta(key, value) VALUES(?, ?);" << key
                             << "garbage";
    }
    EXPECT_FALSE(session.loadTextPosition().has_value());
    EXPECT_DOUBLE_EQ(session.loadAudioPosition(), 0.0);
}
