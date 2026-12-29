# C++ Usage Guide

This guide shows how to assemble the public C++ APIs for common tasks. It
complements the module READMEs and the generated API reference. Examples are
illustrative; see `tests/` and `tools/demo/main.cpp` for runnable code.

## 1. Register and open a book

```cpp
#include "reader/App/LibraryService.hpp"
#include "reader/App/BookSession.hpp"

LibraryService library("/path/to/library.db");
library.prepare();

auto record = library.addBook("books/my-book", "My Book", "Author");
library.setTextSource(record.id, "story.epub"); // relative to bookDir

BookSession session(record.bookDir);
session.prepare(/*prepareAudio=*/true); // scans/probes audio metadata
session.importTextFile("story.epub");   // emits TextImported
library.touchOpened(record.id);
```

Text import is independent of audio/transcription: nodes, tokens and the FTS5
index are ready as soon as `importTextFile()` returns.

## 2. Read text and search

```cpp
#include "reader/Text/TextStore.hpp"

TextStore text(session.store());
auto nodes = text.nodes();                    // display order
auto tokens = text.tokensForNode(nodes.front().id);

SearchOptions opts;
opts.limit = 20;
opts.prefixLast = true;
opts.sort = SearchSort::Relevance;

SearchResult result = session.search("sync", opts);
for (const auto& hit : result.hits) {
    // hit.nodeId, hit.displayStart/End (UTF-8 bytes, canonical document),
    // hit.nodeDisplayStart/End (bytes within the node), hit.snippet
    auto token = text.tokenAtDisplayOffset(hit.displayStart);
}
```

Search supports plain AND terms, quoted phrases, prefix (`word*` or
`prefixLast`), paging via `limit`/`offset` and snippets sized by
`snippetRadius`. Malformed queries throw `std::runtime_error`.

## 3. Background synchronization

Choose between per-book pipeline and multi-book orchestrator. Both use
`JobScheduler` workers and a `TranscriberPool`; all progress is persisted in the
book's SQLite cache.

### Single book via `SyncPipeline`

```cpp
#include "reader/App/JobScheduler.hpp"
#include "reader/App/SyncPipeline.hpp"
#include "reader/App/Transcriber.hpp"

JobScheduler scheduler(/*workerCount=*/0, /*reservedForeground=*/0);

SyncPipeline::Config cfg;
cfg.modelPath = "external/whisper.cpp/models/ggml-tiny.bin";
cfg.modelVersion = "ggml-tiny";
cfg.language = "en";
cfg.chunkSeconds = 30.0;
cfg.maxTranscribers = 1;

SyncPipeline pipeline(scheduler, session, cfg,
                      [path = cfg.modelPath] { return makeWhisperTranscriber(path); });

pipeline.requestAround(/*centerSeconds=*/120.0, /*behind=*/1, /*ahead=*/3,
                       JobPriority::P0UserImmediate);
pipeline.requestRange(0.0, pipeline.audioDuration(), JobPriority::P2CurrentRest);
// Jobs are deduped by chunk range; higher priority replaces lower priority.
```

`processRange()` can also be called directly from a task when the caller owns
scheduling; it skips covered/cached chunks, records failures in `coverage` and
propagates `JobCancelled`.

### Multiple books via `SyncOrchestrator`

```cpp
#include "reader/App/SyncOrchestrator.hpp"

OrchestratorConfig ocfg;
ocfg.sync = cfg;
ocfg.maxTranscribers = 1;
ocfg.processOtherBooksWhenIdle = true;

SyncOrchestrator orchestrator(scheduler, ocfg,
                              [path = cfg.modelPath] { return makeWhisperTranscriber(path); });
orchestrator.attachBook(session.bookDir(), session);

// Report user activity; cheap and non-blocking.
orchestrator.setFocus(Focus{session.bookDir(), ReadingMode::Audio, {}, 120.0, true, 1.0});
// Or jump to a destination (search hit / explicit sync):
orchestrator.requestSyncAt(session.bookDir(), textPosition);

// Coarse progress for a UI indicator:
SyncProgress progress = orchestrator.progress(session.bookDir());
// progress.state: Unavailable|Idle|Working|Complete|Degraded
// progress.fraction, coveredSeconds, totalSeconds, pendingJobs

orchestrator.subscribe([](const OrchestratorEvent& event) {
    // Progress / BookCompleted / BookDegraded / AnchorMapUpdated
    // May be called from worker threads; marshal to your UI thread.
});

orchestrator.detachBook(session.bookDir());
orchestrator.shutdown(); // waits for running orchestrator jobs
scheduler.shutdown();
```

Focus planning uses chunk priorities P0 (current), P1 (prefetch
ahead/behind) and P2 (rest of focused book), and uses P3 for other unfinished
books only when no focused P0–P2 work remains. Set
`setBackgroundProcessing(false)` to stop P2/P3 work. Attaching a book checks the
stored invalidation signature (`audioFingerprint|model|languages|textHash`) and
clears anchors/coverage if text/audio/model settings changed.

## 4. Query the sync map and anchors

```cpp
#include "reader/Sync/SyncService.hpp"
#include "reader/Sync/SyncMap.hpp"

SyncMap map = session.syncMap(/*includeTentative=*/true);
auto position = map.audioToText(42.5);        // optional<TextPosition>, clamped
if (position) {
    auto seconds = map.textToAudio(*position); // optional<double>, in range only
}
auto interval = map.audioInterval(42.5);      // bracketing anchors, if any
```

- `AnchorStore::addAnchor()` enforces monotonic audio/text order and replaces a
  same-time anchor only when confidence is at least as high.
- Successful alignment persists `Confirmed` or `Tentative` anchors and marks
  coverage `Processed`; low-confidence or failed chunks remain `Unresolved` or
  `Failed` for bounded retry.
- `CoverageStore::missingRanges(duration, chunkSeconds, algorithmVersion)`
  returns unprocessed chunks; `TranscriptStore` caches structured transcripts by
  `contentHash|model|language|optionsHash` and rebases timestamps on load.

## 5. Playback

```cpp
#include "reader/App/PlaybackController.hpp"

NullAudioOutput output; // real platform AudioOutput can replace this
PlaybackController player(*session.audio(), output);
player.setListener([](const PlaybackEvent& event) {
    // Stopped / Playing / Paused / Ended
});

player.play();
player.seekTo(60.0);       // asynchronous; position() reflects target immediately
player.waitUntilSeekApplied();
double now = player.position();
double total = player.duration();
player.pause();
player.stop();
```

`PlaybackController` decodes 48 kHz stereo float audio on its own worker thread,
buffers a small lead and derives the clock from `AudioOutput::playedSeconds()`.
Destroy the controller before its `AudioFilesBase` and `AudioOutput`.

## 6. Low-level core usage (without `BookSession`)

```cpp
#include "reader/Audio/Audio.hpp"
#include "reader/Storage/BookStore.hpp"
#include "reader/Text/TextImporter.hpp"
#include "reader/Text/TextStore.hpp"
#include "reader/Sync/SyncService.hpp"

BookStore store("books/my-book");
store.prepare();

AudioFilesBase audio(store);          // shares the Store connection
audio.prepare();

TextImporter(store).importFile("books/my-book/book.fb2");
TextStore text(store);
SyncService sync(store);

Decoder decoder(audio, AudioTarget::whisper()); // one per worker
decoder.seekTo(30.0);
auto samples = decoder.decodeNext(30.0);

AudioTranscriber transcriber("external/whisper.cpp/models/ggml-tiny.bin");
transcriber.changeLanguage("en");
TranscriptResult transcript = transcriber.transcribeSamplesDetailed(samples, 30.0);

AlignmentConfig alignCfg;
alignCfg.modelVersion = "ggml-tiny";
AlignmentResult aligned = sync.alignTranscript(transcript, alignCfg);
if (aligned.accepted) {
    auto map = sync.syncMap();
    auto pos = map.audioToText(50.0);
}
```

Remember:

- `Decoder` and `AudioTranscriber` are **not thread-safe**; use one decoder per
  thread and a `TranscriberPool` for shared transcribers.
- `BookStore` methods serialize through its recursive mutex; avoid holding the
  lock during decoding/transcription. Keep write transactions short.
- `AudioFilesBase`, `TextStore`, `SyncService` and `BookSession` storage methods
  share the same `BookStore` when constructed with the same store reference.

## 7. Listening to events

`BookSession::subscribe()` emits `BookEvent`s for `TextImported`,
`SyncMapChanged` and `PositionChanged`. Listeners run synchronously on the
emitting thread (which may be a worker thread); exceptions are swallowed and
logged. Unsubscribe with the returned id. In Flutter/C API these events are
queued in the engine and drained with `reader_engine_poll_events_json()`; see
[capi.md](capi.md).
