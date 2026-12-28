#include "reader/Timer.hpp"

#include "reader/App/BookSession.hpp"
#include "reader/App/JobScheduler.hpp"
#include "reader/App/SyncOrchestrator.hpp"
#include "reader/App/Transcriber.hpp"
#include "reader/Audio/Audio.hpp"
#include "reader/Logging/logging.hpp"
#include "reader/Storage/BookStore.hpp"
#include "reader/Sync/Anchor.hpp"
#include "reader/Sync/SyncMap.hpp"
#include "reader/Sync/SyncService.hpp"
#include "reader/Text/TextImporter.hpp"
#include "reader/Text/TextModel.hpp"
#include "reader/Text/TextStore.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

namespace {

// Whisper is trained on 30-second windows, so we decode the book in such chunks.
constexpr double kWhisperChunkSeconds = 30.0;

// Keep the demo short: process only the first few chunks.
constexpr int kMaxChunks = 2;

// How many files/nodes/tokens to print.
constexpr int kPreviewFiles = 3;
constexpr int kPreviewNodes = 4;
constexpr int kPreviewTokens = 10;

const char* kDefaultBookDir = "books/my-book";
const char* kDefaultModelPath = "external/whisper.cpp/models/ggml-tiny.bin";
const char* kFallbackText = "This is a small demo text imported into the canonical text "
                            "store. It has several sentences and words for search.";

std::string toLower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}

bool isTextFile(const std::filesystem::path& path) {
    const std::string ext = toLower(path.extension().string());
    return ext == ".txt" || ext == ".fb2" || ext == ".epub";
}

std::string findTextSourceIn(const std::filesystem::path& dir) {
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) {
        return {};
    }

    std::vector<std::filesystem::path> candidates;
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (ec) {
            break;
        }
        if (entry.is_regular_file(ec) && isTextFile(entry.path())) {
            candidates.push_back(entry.path());
        }
    }

    // Deterministic choice regardless of filesystem iteration order.
    std::sort(candidates.begin(), candidates.end());
    return candidates.empty() ? std::string{} : candidates.front().string();
}

/// Looks for .txt/.fb2/.epub next to the audio first, then in the parent folder.
std::string findTextSource(const std::string& bookDir) {
    const std::filesystem::path dir(bookDir);
    if (std::string found = findTextSourceIn(dir); !found.empty()) {
        return found;
    }
    const std::filesystem::path parent = dir.parent_path();
    return parent.empty() ? std::string{} : findTextSourceIn(parent);
}

/// Truncates UTF-8 text without cutting in the middle of a multi-byte character.
std::string clipUtf8(const std::string& text, size_t maxBytes) {
    if (text.size() <= maxBytes) {
        return text;
    }
    size_t end = maxBytes;
    while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) {
        --end;
    }
    return text.substr(0, end) + "...";
}

/// Replaces newlines so snippets stay on one terminal line.
std::string singleLine(std::string text) {
    std::replace(text.begin(), text.end(), '\n', ' ');
    std::replace(text.begin(), text.end(), '\r', ' ');
    return text;
}

std::string pickSearchQuery(const std::vector<TextToken>& tokens) {
    for (const auto& token : tokens) {
        if (token.text.size() >= 4) {
            return token.text;
        }
    }
    return tokens.empty() ? std::string{} : tokens.front().text;
}

void printAudioInfo(const AudioFilesBase& audio) {
    std::cout << "Files: " << audio.fileCount() << ", total: " << std::fixed << std::setprecision(1)
              << audio.totalSeconds() << " s\n";
    const int preview = std::min(audio.fileCount(), kPreviewFiles);
    for (int i = 0; i < preview; ++i) {
        const FileInfo file = audio.getFile(i);
        std::cout << "  [" << i << "] " << file.relPath << " (" << file.codec << ", "
                  << file.duration << " s)\n";
    }
    if (audio.fileCount() > preview) {
        std::cout << "  ...\n";
    }
}

void demoText(BookStore& store, const std::string& textSource, ScopedTimer& timer) {
    std::cout << "\n=== 2) Text ===\n";

    TextImporter importer(store);
    TextImportResult imported;
    if (!textSource.empty()) {
        imported = importer.importFile(textSource);
        std::cout << "Imported: " << textSource << "\n";
    } else {
        imported = importer.importText(kFallbackText, "txt", "<demo>");
        std::cout << "No book text found; imported built-in demo text instead\n";
    }
    timer("Text import + FTS5 index");

    std::cout << "Import result: imported=" << std::boolalpha << imported.imported
              << ", unchanged=" << imported.unchanged << ", nodes=" << imported.nodeCount
              << ", tokens=" << imported.tokenCount << ", bytes=" << imported.displayLength << "\n";

    TextStore text(store);
    const auto doc = text.document();
    if (!doc.has_value()) {
        std::cout << "No text document in the store\n";
        return;
    }
    std::cout << "Document: format=" << doc->sourceFormat << ", nodes=" << doc->nodeCount
              << ", tokens=" << doc->tokenCount << "\n";

    // ---- Nodes: chapters/headings/paragraphs/sentences in display order ----
    const auto nodes = text.nodes();
    std::cout << "First nodes:\n";
    for (int i = 0; i < std::min<int>(static_cast<int>(nodes.size()), kPreviewNodes); ++i) {
        const auto& node = nodes[static_cast<size_t>(i)];
        std::cout << "  #" << node.id << " " << textNodeKindName(node.kind) << " @"
                  << node.displayStart << ": \"" << clipUtf8(singleLine(node.displayText), 64)
                  << "\"\n";
    }

    // ---- Tokens: normalized words with display byte spans ----
    const int64_t tokenPreview = std::min<int64_t>(doc->tokenCount, kPreviewTokens);
    const auto firstTokens = text.tokensInRange(0, tokenPreview);
    std::cout << "First tokens:";
    for (const auto& token : firstTokens) {
        std::cout << " '" << token.text << "'";
    }
    std::cout << "\n";

    if (!nodes.empty()) {
        const auto token = text.tokenAtDisplayOffset(nodes.front().displayStart);
        if (token.has_value()) {
            std::cout << "tokenAtDisplayOffset(" << nodes.front().displayStart << ") -> '"
                      << token->text << "' (global index " << token->globalIndex << ")\n";
        }
    }

    // ---- Full-text search through the FTS5 index ----
    const std::string query = pickSearchQuery(firstTokens);
    if (!query.empty()) {
        SearchOptions options;
        options.limit = 3;
        const SearchResult result = text.search(query, options);
        std::cout << "Search \"" << query << "\": total=" << result.totalMatches
                  << ", shown=" << result.hits.size() << ", fts=\"" << result.ftsQuery << "\"\n";
        for (const auto& hit : result.hits) {
            std::cout << "  score=" << std::fixed << std::setprecision(2) << hit.score
                      << " token=" << hit.globalTokenIndex << ": \"" << clipUtf8(hit.snippet, 80)
                      << "\"\n";
        }
    }
    timer("Text queries (nodes/tokens/search)");
}

void demoAnchors(SyncService& sync, TextStore& text, ScopedTimer& timer) {
    std::cout << "\n=== 4) Anchors & SyncMap ===\n";

    const auto anchors = sync.anchors().anchors();
    std::cout << "Stored anchors: " << anchors.size() << "\n";
    const int preview = std::min<int>(static_cast<int>(anchors.size()), 5);
    for (int i = 0; i < preview; ++i) {
        const auto& anchor = anchors[static_cast<size_t>(i)];
        std::cout << "  @" << std::fixed << std::setprecision(2) << anchor.audioSeconds
                  << " s -> token " << anchor.globalTokenIndex << " (node " << anchor.nodeId
                  << ", conf " << anchor.confidence << ", " << anchorStatusName(anchor.status)
                  << ")\n";
    }

    const SyncMap map = sync.syncMap();
    std::cout << "SyncMap: " << map.size() << " anchor(s), monotonic=" << std::boolalpha
              << map.isMonotonic() << "\n";
    if (anchors.empty()) {
        std::cout << "No anchors yet (alignment needs matching book text)\n";
        timer("Anchors & SyncMap queries");
        return;
    }

    // Show audio -> text -> audio mapping between two anchors (or at one anchor).
    double probeAudio = anchors.front().audioSeconds;
    if (anchors.size() >= 2) {
        probeAudio = 0.5 * (anchors.front().audioSeconds + anchors[1].audioSeconds);
    }
    const auto mapped = sync.audioToText(probeAudio);
    if (mapped.has_value()) {
        std::cout << "audioToText(" << std::fixed << std::setprecision(2) << probeAudio
                  << " s) -> global token " << mapped->globalTokenIndex << ", char offset "
                  << mapped->charOffset << "\n";
        const auto token = text.tokenAtDisplayOffset(mapped->charOffset);
        if (token.has_value()) {
            std::cout << "  mapped word: '" << token->text << "'\n";
        }
        const auto audioBack = sync.textToAudio(*mapped);
        if (audioBack.has_value()) {
            std::cout << "textToAudio(mapped position) -> " << *audioBack << " s\n";
        }
    }
    const auto previous = sync.previousAnchor(probeAudio + 1e-3);
    if (previous.has_value()) {
        std::cout << "previousAnchor(" << probeAudio + 1e-3 << " s) -> audio "
                  << previous->audioSeconds << " s, token " << previous->globalTokenIndex << "\n";
    }
    timer("Anchors & SyncMap queries");
}

/// Self-contained AnchorStore/SyncMap API example in a throw-away temp book.
/// It always works, even when the real transcription cannot be aligned.
void demoAnchorStoreApi(ScopedTimer& timer) {
    std::cout << "\n-- AnchorStore + SyncMap API example (temporary demo book) --\n";

    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "reader_anchor_demo";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);

    BookStore demoStore(dir.string());
    demoStore.prepare();
    TextImporter(demoStore).importText("Alpha beta gamma delta epsilon zeta.", "txt",
                                       "<anchor-demo>");
    TextStore demoText(demoStore);
    SyncService demoSync(demoStore);

    const auto tokens = demoText.tokensInRange(0, 5);
    if (tokens.size() < 5) {
        std::cout << "Not enough demo tokens\n";
        std::filesystem::remove_all(dir);
        return;
    }

    auto makeAnchor = [](double audioSeconds, const TextToken& token) {
        Anchor anchor;
        anchor.audioSeconds = audioSeconds;
        anchor.nodeId = token.nodeId;
        anchor.tokenIndex = token.tokenIndex;
        anchor.globalTokenIndex = token.globalIndex;
        anchor.charOffset = token.displayStart;
        anchor.confidence = 0.95;
        anchor.status = AnchorStatus::Confirmed;
        anchor.algorithmVersion = 1;
        anchor.modelVersion = "demo";
        return anchor;
    };

    const auto first = demoSync.anchors().addAnchor(makeAnchor(0.0, tokens[0]));
    const auto second = demoSync.anchors().addAnchor(makeAnchor(4.0, tokens[4]));
    if (!first.has_value() || !second.has_value()) {
        std::cout << "Failed to add demo anchors\n";
        std::filesystem::remove_all(dir);
        return;
    }
    std::cout << "Added anchors: @" << first->audioSeconds << " s -> token "
              << first->globalTokenIndex << ", @" << second->audioSeconds << " s -> token "
              << second->globalTokenIndex << "\n";

    const SyncMap map = demoSync.syncMap();
    const auto midpoint = demoSync.audioToText(2.0);
    if (midpoint.has_value()) {
        std::cout << "audioToText(2.0 s) -> global token " << midpoint->globalTokenIndex;
        const auto word = demoText.tokenAtDisplayOffset(midpoint->charOffset);
        if (word.has_value()) {
            std::cout << " ('" << word->text << "')";
        }
        std::cout << "\n";
        const auto back = demoSync.textToAudio(*midpoint);
        if (back.has_value()) {
            std::cout << "textToAudio(interpolated position) -> " << *back << " s\n";
        }
    }
    std::cout << "SyncMap: " << map.size() << " anchor(s), monotonic=" << std::boolalpha
              << map.isMonotonic() << "\n";
    timer("AnchorStore + SyncMap API example");
    std::filesystem::remove_all(dir);
}

/// Writes a short 16-bit mono PCM WAV containing a quiet sine wave.
bool writeDemoWav(const std::filesystem::path& path, double seconds, int sampleRate = 16000) {
    const auto frames = static_cast<std::uint32_t>(seconds * sampleRate);
    const std::uint32_t dataBytes = frames * 2;
    std::ofstream out(path, std::ios::binary);
    if (!out) {
        return false;
    }
    auto u32 = [&](std::uint32_t value) {
        out.write(reinterpret_cast<const char*>(&value), sizeof(value));
    };
    auto u16 = [&](std::uint16_t value) {
        out.write(reinterpret_cast<const char*>(&value), sizeof(value));
    };
    out.write("RIFF", 4);
    u32(36 + dataBytes);
    out.write("WAVEfmt ", 8);
    u32(16);
    u16(1);
    u16(1);
    u32(static_cast<std::uint32_t>(sampleRate));
    u32(static_cast<std::uint32_t>(sampleRate * 2));
    u16(2);
    u16(16);
    out.write("data", 4);
    u32(dataBytes);
    for (std::uint32_t i = 0; i < frames; ++i) {
        const double t = static_cast<double>(i) / sampleRate;
        const auto sample =
            static_cast<std::int16_t>(std::sin(2.0 * 3.14159265 * 440.0 * t) * 4000.0);
        out.write(reinterpret_cast<const char*>(&sample), sizeof(sample));
    }
    return static_cast<bool>(out);
}

/**
 * Self-contained SyncOrchestrator API example in a temporary book.
 *
 * Shows the GUI-facing flow: prepare a BookSession, attach it, subscribe to
 * coarse progress events, report focus/destinations, read progress/coverage,
 * and shut down. Only runs live when the Whisper model file exists.
 */
void demoOrchestratorApi(const std::string& modelPath, ScopedTimer& timer) {
    std::cout << "\n=== 5) SyncOrchestrator (multi-book, focus-driven sync) ===\n";

    if (!std::filesystem::is_regular_file(modelPath)) {
        std::cout << "Whisper model not found at '" << modelPath
                  << "'; showing orchestrator call flow without live execution:\n"
                  << "  SyncOrchestrator orchestrator(scheduler, config, transcriberFactory);\n"
                  << "  int id = orchestrator.subscribe(onProgressEvent);\n"
                  << "  orchestrator.attachBook(bookId, session);\n"
                  << "  Focus focus{bookId, ReadingMode::Text, tokenPosition};\n"
                  << "  orchestrator.setFocus(focus);  // P0 focus + P1 prefetch + P2 rest\n"
                  << "  orchestrator.requestSyncAt(bookId, searchHitPosition);\n"
                  << "  orchestrator.requestSyncAroundAudio(bookId, playheadSeconds);\n"
                  << "  SyncProgress p = orchestrator.progress(bookId);\n"
                  << "  orchestrator.unsubscribe(id);\n"
                  << "  orchestrator.shutdown();\n";
        timer("SyncOrchestrator API example (skipped live run)");
        return;
    }

    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / "reader_orchestrator_demo";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir);

    struct Cleanup {
        std::filesystem::path dir;
        ~Cleanup() {
            std::error_code cleanupError;
            std::filesystem::remove_all(dir, cleanupError);
        }
    } cleanup{dir};

    if (!writeDemoWav(dir / "audio.wav", 6.0)) {
        std::cout << "Could not create demo WAV\n";
        return;
    }

    BookSession session(dir.string());
    session.prepare(true);
    session.importText("Alpha beta gamma delta. Epsilon zeta eta theta. Iota kappa lambda mu.",
                       "txt", "<orchestrator-demo>");

    const std::string bookId = session.bookDir();
    JobScheduler scheduler(2);

    OrchestratorConfig config;
    config.sync.modelPath = modelPath;
    config.sync.modelVersion = std::filesystem::path(modelPath).stem().string();
    config.sync.chunkSeconds = 6.0;
    config.sync.maxTranscribers = 1;
    config.maxTranscribers = 1;
    config.prefetchAheadSeconds = 30.0;
    config.maxChunkRetries = 1;

    SyncOrchestrator orchestrator(scheduler, config,
                                  [modelPath] { return makeWhisperTranscriber(modelPath); });

    const int listenerId = orchestrator.subscribe([](const OrchestratorEvent& event) {
        const char* name = "Progress";
        if (event.type == OrchestratorEvent::Type::BookCompleted) {
            name = "BookCompleted";
        } else if (event.type == OrchestratorEvent::Type::BookDegraded) {
            name = "BookDegraded";
        } else if (event.type == OrchestratorEvent::Type::AnchorMapUpdated) {
            name = "AnchorMapUpdated";
        }
        std::cout << "  [orchestrator event] " << name << " book=" << event.book
                  << " state=" << static_cast<int>(event.progress.state)
                  << " fraction=" << std::fixed << std::setprecision(2) << event.progress.fraction
                  << "\n";
    });

    orchestrator.attachBook(bookId, session);
    orchestrator.setBackgroundProcessing(true);

    // Reporting the user's current reading position drives P0/P1 work.
    const auto tokens = session.tokensInRange(0, 2);
    Focus focus;
    focus.book = bookId;
    focus.mode = ReadingMode::Text;
    if (!tokens.empty()) {
        focus.textPosition.nodeId = tokens.front().nodeId;
        focus.textPosition.tokenIndex = tokens.front().tokenIndex;
        focus.textPosition.globalTokenIndex = tokens.front().globalIndex;
        focus.textPosition.charOffset = tokens.front().displayStart;
    }
    orchestrator.setFocus(focus);

    scheduler.waitIdle();
    SyncProgress progress = orchestrator.progress(bookId);
    std::cout << "After focus sync: complete=" << std::boolalpha << progress.complete
              << ", covered=" << std::fixed << std::setprecision(2) << progress.coveredSeconds
              << "/" << progress.totalSeconds << " s, fraction=" << progress.fraction << "\n";
    std::cout << "isCovered(0..6 s): " << std::boolalpha << orchestrator.isCovered(bookId, 0.0, 6.0)
              << "\n";
    std::cout << "Unfinished books: " << orchestrator.unfinishedBooks().size() << "\n";

    // Explicit destination intents for jump/search/Synchronize/Recognize flows.
    if (!tokens.empty()) {
        TextPosition position;
        position.nodeId = tokens.front().nodeId;
        position.tokenIndex = tokens.front().tokenIndex;
        position.globalTokenIndex = tokens.front().globalIndex;
        position.charOffset = tokens.front().displayStart;
        orchestrator.requestSyncAt(bookId, position);
    }
    orchestrator.requestSyncAroundAudio(bookId, 3.0);
    orchestrator.clearFocus();
    scheduler.waitIdle();

    progress = orchestrator.progress(bookId);
    std::cout << "Final state=" << static_cast<int>(progress.state)
              << ", pendingJobs=" << progress.pendingJobs << "\n";

    orchestrator.unsubscribe(listenerId);
    orchestrator.shutdown();
    scheduler.shutdown();
    timer("SyncOrchestrator API example");
}

} // namespace

int main(int argc, char** argv) {
    const std::string bookDir = argc > 1 ? argv[1] : kDefaultBookDir;
    const std::string modelPath = argc > 2 ? argv[2] : kDefaultModelPath;
    const std::string textSource =
        (argc > 3 && argv[3][0] != '\0') ? argv[3] : findTextSource(bookDir);
    const std::string language = argc > 4 ? argv[4] : "";

    try {
        Logging::Init();
        spdlog::info("Application started");

        ScopedTimer timer;
        std::cout << "Book: " << bookDir << "\n";
        if (!textSource.empty()) {
            std::cout << "Text source: " << textSource << "\n";
        }

        // ============================================================
        //  1) AUDIO: metadata, decode, seek, transcribe
        // ============================================================
        std::cout << "\n=== 1) Audio ===\n";

        AudioFilesBase audio(bookDir);
        audio.prepare();
        timer("AudioFilesBase::prepare() (scan + metadata cache)");
        printAudioInfo(audio);

        AudioTarget target = AudioTarget::whisper();
        Decoder decoder(audio, target);
        std::cout << "Decoder target: " << target.sampleRate << " Hz, " << target.channels
                  << " channel(s)\n";

        // Decode a short probe to show the raw sample format (16 kHz mono F32).
        decoder.seekTo(0.0);
        const auto probe = decoder.decodeNext(1.0);
        timer("Decoder: seekTo(0) + decodeNext(1 s)");
        std::cout << "Probe: " << probe.size() << " float samples ("
                  << static_cast<double>(probe.size()) / target.sampleRate << " s)\n";

        // ============================================================
        //  2) TEXT: import, canonical nodes/tokens, FTS5 search
        // ============================================================
        BookStore store(bookDir);
        store.prepare();
        timer("BookStore::prepare() (schema + migrations)");

        demoText(store, textSource, timer);

        // ============================================================
        //  3) TRANSCRIPTION -> ANCHOR ALIGNMENT
        // ============================================================
        std::cout << "\n=== 3) Transcription + Anchor alignment ===\n";

        AudioTranscriber transcriber(modelPath);
        if (!language.empty()) {
            // ISO-639-1 code such as "ru" or "en"; empty keeps auto-detection.
            transcriber.changeLanguage(language);
        }
        timer("AudioTranscriber init (Whisper model loaded)");

        SyncService sync(store);
        AlignmentConfig alignConfig;
        // Request one anchor roughly in the middle of each 30-second chunk.
        alignConfig.nominalAnchorSeconds = kWhisperChunkSeconds / 2.0;
        alignConfig.modelVersion = std::filesystem::path(modelPath).stem().string();

        decoder.seekTo(0.0);
        timer("Decoder seekTo(0)");

        int chunkIndex = 0;
        while (!decoder.finished() && chunkIndex < kMaxChunks) {
            const double chunkStart = decoder.getPosition();
            const auto samples = decoder.decodeNext(kWhisperChunkSeconds);
            if (samples.empty()) {
                break;
            }
            std::cout << "\n-- Chunk " << (chunkIndex + 1) << " [" << std::fixed
                      << std::setprecision(1) << chunkStart << " s, " << samples.size()
                      << " samples] --\n";
            timer("Decoder: decodeNext(30 s)");

            const TranscriptResult transcript =
                transcriber.transcribeSamplesDetailed(samples, chunkStart);
            timer("AudioTranscriber: transcribeSamplesDetailed(30 s)");
            if (transcript.noSpeech) {
                std::cout << "Whisper: no speech detected\n";
            } else {
                std::cout << "Whisper (" << transcript.language << "): \""
                          << clipUtf8(singleLine(transcript.fullText()), 160) << "\"\n";
            }

            const AlignmentResult alignment = sync.alignTranscript(transcript, alignConfig);
            timer("SyncService::alignTranscript()");
            if (alignment.accepted) {
                std::cout << "Anchor accepted: audio " << alignment.candidate.audioSeconds
                          << " s -> global token " << alignment.candidate.globalTokenIndex
                          << ", confidence=" << alignment.confidence
                          << ", status=" << anchorStatusName(alignment.candidate.status)
                          << ", matched=" << alignment.matchedTokens << "/"
                          << alignment.transcriptTokens << "\n";
            } else {
                std::cout << "Alignment not accepted: reason=" << alignment.reason
                          << ", confidence=" << alignment.confidence << "\n";
            }

            ++chunkIndex;
        }

        // Persist the transcription progress, like the original prototype did.
        const double position = decoder.getPosition();
        audio.savePosition(AudioFilesBase::kKeyTranscribe, position);
        std::cout << "\nSaved transcription position: "
                  << audio.loadPosition(AudioFilesBase::kKeyTranscribe) << " / "
                  << audio.totalSeconds() << " s\n";

        // ============================================================
        //  4) ANCHORS: persist, inspect, interpolate via SyncMap
        // ============================================================
        TextStore text(store);
        demoAnchors(sync, text, timer);
        demoAnchorStoreApi(timer);
        demoOrchestratorApi(modelPath, timer);
    } catch (const std::exception& e) {
        std::cerr << "FATAL: " << e.what() << "\n";
        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}
