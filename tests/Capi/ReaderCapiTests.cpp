#include "Audio/fixtures/AudioGenerator.hpp"
#include "reader/capi/reader_capi.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

namespace fs = std::filesystem;

namespace {

template <typename Predicate> bool waitFor(Predicate predicate, int timeoutMs = 3000) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        if (predicate()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return predicate();
}

std::string take(char* value) {
    if (value == nullptr) {
        return std::string("<null:") + reader_last_error() + ">";
    }
    std::string out(value);
    reader_free(value);
    return out;
}

std::string extractNumber(const std::string& json, const std::string& key, size_t start = 0) {
    const std::string needle = "\"" + key + "\":";
    const size_t pos = json.find(needle, start);
    if (pos == std::string::npos) {
        return {};
    }
    size_t begin = pos + needle.size();
    size_t end = begin;
    while (end < json.size() &&
           (std::isdigit(static_cast<unsigned char>(json[end])) != 0 || json[end] == '-' ||
            json[end] == '.' || json[end] == 'e' || json[end] == 'E' || json[end] == '+')) {
        ++end;
    }
    return json.substr(begin, end - begin);
}

std::string extractString(const std::string& json, const std::string& key, size_t start = 0) {
    const std::string needle = "\"" + key + "\":\"";
    const size_t pos = json.find(needle, start);
    if (pos == std::string::npos) {
        return {};
    }
    const size_t begin = pos + needle.size();
    const size_t end = json.find('"', begin);
    if (end == std::string::npos) {
        return {};
    }
    return json.substr(begin, end - begin);
}

std::string findObject(const std::string& arrayJson, const std::string& fieldSubstring) {
    size_t pos = 0;
    while ((pos = arrayJson.find('{', pos)) != std::string::npos) {
        const size_t end = arrayJson.find('}', pos);
        if (end == std::string::npos) {
            break;
        }
        const std::string object = arrayJson.substr(pos, end - pos + 1);
        if (object.find(fieldSubstring) != std::string::npos) {
            return object;
        }
        pos = end + 1;
    }
    return {};
}

class ReaderCapiTest : public ::testing::Test {
  protected:
    fs::path tempDir;
    fs::path bookDir;
    fs::path libraryDb;
    std::string libraryDbPath;

    void SetUp() override {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        tempDir = fs::temp_directory_path() / ("reader_capi_test_" + std::to_string(stamp));
        bookDir = tempDir / "book";
        libraryDb = tempDir / "library.db";
        libraryDbPath = libraryDb.string();
        fs::create_directories(bookDir);
        AudioTest::generateWav(bookDir / "audio.wav", 3.0, 16000, 1, 440.0);
        std::ofstream out(bookDir / "story.txt");
        out << "Alpha bravo charlie. Delta echo foxtrot.\n\nSecond paragraph here.";
        out.close();
    }

    void TearDown() override {
        std::error_code ec;
        fs::remove_all(tempDir, ec);
    }

    ReaderEngine* makeEngine(const char* modelPath = "") {
        ReaderEngineConfig config{};
        config.library_db_path = libraryDbPath.c_str();
        config.model_path = modelPath;
        config.worker_count = 1;
        config.max_transcribers = 1;
        config.chunk_seconds = 30.0;
        return reader_engine_create(&config);
    }
};

} // namespace

TEST_F(ReaderCapiTest, LibraryRegistryRoundTrip) {
    ReaderEngine* engine = makeEngine();
    ASSERT_NE(engine, nullptr) << reader_last_error();
    EXPECT_EQ(reader_capi_abi_version(), READER_CAPI_ABI_VERSION);

    const std::string added =
        take(reader_library_add_json(engine, bookDir.string().c_str(), "Title", "Author"));
    EXPECT_NE(added.find("\"title\":\"Title\""), std::string::npos) << added;
    const std::string idText = extractNumber(added, "id");
    ASSERT_FALSE(idText.empty());
    const int64_t bookId = std::stoll(idText);

    std::string list = take(reader_library_list_json(engine));
    EXPECT_NE(list.find("\"title\":\"Title\""), std::string::npos) << list;

    EXPECT_EQ(reader_library_update(engine, bookId, "New Title", "Author 2"), 1);
    list = take(reader_library_list_json(engine));
    EXPECT_NE(list.find("\"title\":\"New Title\""), std::string::npos) << list;

    const std::string textPath = (bookDir / "story.txt").string();
    EXPECT_EQ(reader_library_set_text_source(engine, bookId, textPath.c_str(), "txt"), 1);
    list = take(reader_library_list_json(engine));
    EXPECT_NE(list.find("\"textFormat\":\"txt\""), std::string::npos) << list;

    EXPECT_EQ(reader_library_remove(engine, bookId), 1);
    EXPECT_EQ(take(reader_library_list_json(engine)), "[]");

    reader_engine_destroy(engine);
}

TEST_F(ReaderCapiTest, OpensBookImportsTextSearchesAndPersistsPositions) {
    ReaderEngine* engine = makeEngine();
    ASSERT_NE(engine, nullptr) << reader_last_error();

    ReaderBook* book = reader_book_open_dir(engine, bookDir.string().c_str(), "My Book", "Someone");
    ASSERT_NE(book, nullptr) << reader_last_error();
    const int64_t bookId = reader_book_id(book);
    ASSERT_GT(bookId, 0);

    const std::string info0 = take(reader_book_info_json(book));
    EXPECT_NE(info0.find("\"hasAudio\":true"), std::string::npos) << info0;
    EXPECT_NE(info0.find("\"hasText\":false"), std::string::npos) << info0;

    const std::string imported = take(reader_book_import_text_file_json(book, "story.txt", "txt"));
    EXPECT_NE(imported.find("\"imported\":true"), std::string::npos) << imported;

    const std::string info = take(reader_book_info_json(book));
    EXPECT_NE(info.find("\"hasText\":true"), std::string::npos) << info;
    EXPECT_NE(info.find("\"sourceFormat\":\"txt\""), std::string::npos) << info;

    const std::string blocks = take(reader_book_nodes_json(book, READER_NODES_BLOCKS, 0, 0));
    ASSERT_NE(blocks.find("\"kind\":3"), std::string::npos) << blocks;
    const std::string paragraph = findObject(blocks, "\"kind\":3");
    ASSERT_FALSE(paragraph.empty()) << blocks;
    const int64_t paragraphId = std::stoll(extractNumber(paragraph, "id"));
    EXPECT_NE(paragraph.find("Alpha bravo charlie."), std::string::npos) << paragraph;

    const std::string paged = take(reader_book_nodes_json(book, READER_NODES_BLOCKS, 1, 1));
    EXPECT_EQ(paged.front(), '[');
    EXPECT_NE(paged.find("\"kind\":3"), std::string::npos) << paged;

    const std::string single = take(reader_book_node_json(book, paragraphId));
    EXPECT_NE(single.find("Alpha bravo charlie."), std::string::npos) << single;
    EXPECT_EQ(take(reader_book_node_json(book, 999999)), "null");

    const std::string search = take(reader_book_search_json(book, "echo", 10, 0, 0, 0, 32));
    EXPECT_NE(search.find("\"totalMatches\":1"), std::string::npos) << search;
    EXPECT_NE(search.find("foxtrot"), std::string::npos) << search;
    EXPECT_NE(search.find("\"parentId\":"), std::string::npos) << search;

    const std::string prefix = take(reader_book_search_json(book, "fox", 10, 0, 1, 0, 32));
    EXPECT_NE(prefix.find("\"totalMatches\":1"), std::string::npos) << prefix;

    const std::string badSearch = take(reader_book_search_json(book, "\"", 10, 0, 0, 0, 32));
    EXPECT_TRUE(badSearch.find("<null:") == 0) << badSearch;

    const std::string token = take(reader_book_token_at_offset_json(book, 6));
    EXPECT_NE(token.find("\"text\":\"bravo\""), std::string::npos) << token;
    EXPECT_EQ(take(reader_book_token_at_offset_json(book, -1)), "null");

    // No anchors yet: sync queries stay empty/safe.
    EXPECT_EQ(take(reader_book_sync_map_json(book, 1)), "[]");
    EXPECT_EQ(take(reader_book_coverage_json(book)), "[]");
    const std::string snapshot = take(reader_book_sync_snapshot_json(book, 1.0, 1));
    EXPECT_NE(snapshot.find("\"position\":null"), std::string::npos) << snapshot;
    EXPECT_NE(snapshot.find("\"hasAudio\":true"), std::string::npos) << snapshot;
    EXPECT_TRUE(std::isnan(reader_book_text_to_audio(book, paragraphId, 0, 0, 0, 1)));

    EXPECT_EQ(reader_book_save_text_position(book, paragraphId, 1, 2, 6), 1);
    EXPECT_EQ(reader_book_save_audio_position(book, 1.25), 1);
    const std::string saved = take(reader_book_load_text_position_json(book));
    EXPECT_NE(saved.find("\"nodeId\":" + std::to_string(paragraphId)), std::string::npos) << saved;
    EXPECT_NE(saved.find("\"charOffset\":6"), std::string::npos) << saved;
    EXPECT_DOUBLE_EQ(reader_book_load_audio_position(book), 1.25);

    // Events were queued for import and position saves.
    const std::string events = take(reader_engine_poll_events_json(engine));
    EXPECT_NE(events.find("\"type\":\"text_imported\""), std::string::npos) << events;
    EXPECT_NE(events.find("\"type\":\"position_changed\""), std::string::npos) << events;
    EXPECT_EQ(take(reader_engine_poll_events_json(engine)), "[]");

    // No model configured: sync requests fail cleanly with an error message.
    EXPECT_EQ(reader_book_request_sync_range(book, 0.0, 3.0, 0), 0U);
    EXPECT_NE(std::string(reader_last_error()).find("model"), std::string::npos);

    const std::string stats = take(reader_engine_job_stats_json(engine));
    EXPECT_NE(stats.find("\"workers\":1"), std::string::npos) << stats;

    reader_book_close(book);
    reader_engine_destroy(engine);
}

TEST_F(ReaderCapiTest, SyncProgressAndFocusApisAreOrchestratorBacked) {
    ReaderEngine* engine = makeEngine();
    ASSERT_NE(engine, nullptr) << reader_last_error();
    ReaderBook* book = reader_book_open_dir(engine, bookDir.string().c_str(), "", "");
    ASSERT_NE(book, nullptr) << reader_last_error();
    ASSERT_NE(
        take(reader_book_import_text_file_json(book, "story.txt", "txt")).find("\"imported\":true"),
        std::string::npos);

    const std::string progress = take(reader_book_sync_progress_json(book));
    EXPECT_NE(progress.find("\"state\":\"idle\""), std::string::npos) << progress;
    EXPECT_NE(progress.find("\"totalSeconds\":3"), std::string::npos) << progress;
    EXPECT_NE(progress.find("\"complete\":false"), std::string::npos) << progress;

    EXPECT_EQ(reader_book_set_focus_text(book, 1, 0, 0, 0), 1);
    EXPECT_EQ(reader_book_set_focus_audio(book, 1.0, 1, 1.0), 1);
    EXPECT_EQ(reader_engine_set_background_processing(engine, 0), 1);
    EXPECT_EQ(reader_engine_set_background_processing(engine, 1), 1);
    EXPECT_EQ(reader_book_cancel_sync(book), 0U);

    // No model configured: explicit sync intents fail cleanly with the model error.
    EXPECT_EQ(reader_book_request_sync_at(book, 1, 0, 0, 0), 0);
    EXPECT_NE(std::string(reader_last_error()).find("model"), std::string::npos);
    EXPECT_EQ(reader_book_request_sync_around_audio(book, 1.0), 0);
    EXPECT_NE(std::string(reader_last_error()).find("model"), std::string::npos);

    const std::string events = take(reader_engine_poll_events_json(engine));
    EXPECT_NE(events.find("\"type\":\"sync_progress\""), std::string::npos) << events;
    EXPECT_NE(events.find("\"progress\":{"), std::string::npos) << events;

    reader_book_close(book);
    reader_engine_destroy(engine);
}

TEST_F(ReaderCapiTest, BookLanguageCanBeSetValidatedAndReset) {
    ReaderEngine* engine = makeEngine();
    ASSERT_NE(engine, nullptr) << reader_last_error();
    ReaderBook* book = reader_book_open_dir(engine, bookDir.string().c_str(), "", "");
    ASSERT_NE(book, nullptr) << reader_last_error();

    std::string info = take(reader_book_info_json(book));
    EXPECT_NE(info.find("\"language\":\"\""), std::string::npos) << info;

    EXPECT_EQ(reader_book_set_language(book, "RU"), 1);
    info = take(reader_book_info_json(book));
    EXPECT_NE(info.find("\"language\":\"ru\""), std::string::npos) << info;
    EXPECT_NE(info.find("\"languageSource\":\"manual\""), std::string::npos) << info;

    EXPECT_EQ(reader_book_set_language(book, "xx"), 0);
    EXPECT_NE(std::string(reader_last_error()).find("Unknown language"), std::string::npos);
    info = take(reader_book_info_json(book));
    EXPECT_NE(info.find("\"language\":\"ru\""), std::string::npos) << info;

    EXPECT_EQ(reader_book_set_language(book, ""), 1);
    info = take(reader_book_info_json(book));
    EXPECT_NE(info.find("\"language\":\"\""), std::string::npos) << info;

    // Detection without a configured model fails cleanly.
    EXPECT_EQ(take(reader_book_detect_language_json(book)).rfind("<null:", 0), 0);
    EXPECT_NE(std::string(reader_last_error()).find("model"), std::string::npos);

    reader_book_close(book);
    reader_engine_destroy(engine);
}

TEST_F(ReaderCapiTest, PlatformPowerStateIsReportedAndGatesBackground) {
    ReaderEngineConfig config{};
    config.library_db_path = libraryDbPath.c_str();
    config.worker_count = 1;
    config.max_transcribers = 1;
    config.chunk_seconds = 30.0;
    config.gate_background_on_power = 1;
    ReaderEngine* engine = reader_engine_create(&config);
    ASSERT_NE(engine, nullptr) << reader_last_error();

    std::string power = take(reader_engine_power_state_json(engine));
    EXPECT_NE(power.find("\"powerSource\":\"unknown\""), std::string::npos) << power;
    EXPECT_NE(power.find("\"gateBackgroundOnPower\":true"), std::string::npos) << power;
    // No model configured: background processing is disabled.
    EXPECT_NE(power.find("\"backgroundProcessing\":false"), std::string::npos) << power;
    EXPECT_NE(power.find("\"backgroundActive\":false"), std::string::npos) << power;

    EXPECT_EQ(reader_engine_set_platform_power_state(engine, 1, 0, 0), 1);
    power = take(reader_engine_power_state_json(engine));
    EXPECT_NE(power.find("\"powerSource\":\"battery\""), std::string::npos) << power;
    EXPECT_NE(power.find("\"idle\":false"), std::string::npos) << power;

    EXPECT_EQ(reader_engine_set_platform_power_state(engine, 2, 0, 1), 1);
    power = take(reader_engine_power_state_json(engine));
    EXPECT_NE(power.find("\"powerSource\":\"charging\""), std::string::npos) << power;
    EXPECT_NE(power.find("\"lowPowerMode\":true"), std::string::npos) << power;

    EXPECT_EQ(reader_engine_set_platform_power_state(engine, 9, 0, 0), 0);
    EXPECT_NE(std::string(reader_last_error()).find("power source"), std::string::npos);

    reader_engine_destroy(engine);
}

TEST_F(ReaderCapiTest, PlaybackStateAndEventsWorkHeadlessly) {
    ReaderEngine* engine = makeEngine();
    ASSERT_NE(engine, nullptr) << reader_last_error();
    ReaderBook* book = reader_book_open_dir(engine, bookDir.string().c_str(), "", "");
    ASSERT_NE(book, nullptr) << reader_last_error();

    const std::string playback0 = take(reader_book_playback_json(book));
    EXPECT_NE(playback0.find("\"hasAudio\":true"), std::string::npos) << playback0;
    EXPECT_NE(playback0.find("\"state\":\"stopped\""), std::string::npos) << playback0;

    EXPECT_EQ(reader_book_play(book), 1);
    ASSERT_TRUE(waitFor([&] {
        const std::string json = take(reader_book_playback_json(book));
        const std::string pos = extractNumber(json, "position");
        return !pos.empty() && std::stod(pos) > 0.05;
    })) << take(reader_book_playback_json(book));

    EXPECT_EQ(reader_book_pause(book), 1);
    const std::string paused = take(reader_book_playback_json(book));
    EXPECT_NE(paused.find("\"state\":\"paused\""), std::string::npos) << paused;

    EXPECT_EQ(reader_book_seek(book, 2.0), 1);
    EXPECT_EQ(reader_book_stop(book), 1);

    const std::string events = take(reader_engine_poll_events_json(engine));
    EXPECT_NE(events.find("\"type\":\"playback_state\""), std::string::npos) << events;
    EXPECT_NE(events.find("\"playbackState\":\"playing\""), std::string::npos) << events;
    EXPECT_NE(events.find("\"playbackState\":\"paused\""), std::string::npos) << events;

    reader_book_close(book);
    reader_engine_destroy(engine);
}
