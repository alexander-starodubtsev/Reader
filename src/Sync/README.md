# Sync Module

Header prefix: `include/reader/Sync/`

The sync module turns timed ASR transcripts into monotonic audio↔text anchors,
persists transcript/coverage caches, and answers position queries through
`SyncMap` and `SentenceIndex`. It contains no threads or schedulers; callers
run alignment from `reader_app` jobs.

## Files

| File | Contents |
| --- | --- |
| `Transcript.hpp` | `TranscriptWord`, `TranscriptSegment`, `TranscriptResult` |
| `Anchor.hpp` | `AnchorStatus`, `Anchor`, text position ordering helpers |
| `SyncMap.hpp/.cpp` | Sorted anchor map with monotonic interpolation in both directions |
| `SyncStore.hpp/.cpp` | `AnchorStore`, `TranscriptStore`, `CoverageStore` (SQLite persistence) |
| `Aligner.hpp/.cpp` | Normalized timed-token flattening and banded semi-global alignment |
| `SyncService.hpp/.cpp` | High-level align-and-persist orchestration, map queries, coverage |
| `SentenceIndex.hpp/.cpp` | Binary-searchable sentence boundary/token span index |

## Structured transcripts

`TranscriptResult` contains ordered `TranscriptSegment`s with absolute book
times, optional per-`TranscriptWord` timings/confidence, language/model and
`noSpeech`. `flattenTranscriptTokens()` normalizes segments (or word tokens if
present) into `TranscriptToken`s with timestamps and confidences, splitting
word time spans proportionally across tokens.

## Anchors and `SyncMap`

An `Anchor` maps absolute `audioSeconds` to a text position
(`nodeId`, `tokenIndex`, `globalTokenIndex`, `charOffset`) with confidence,
status (`Tentative`, `Confirmed`, `Rejected`), algorithm version and model
version.

- `AnchorStore::addAnchor()` validates finite/non-negative time, valid text
  position/confidence and strict monotonicity against neighbors. At the same
  audio time it replaces an anchor only when the new confidence is at least as
  high.
- `SyncMap::fromAnchors()` drops rejected/invalid/non-monotonic anchors and
  sorts by audio time. `audioToText()` interpolates global token and char
  offset linearly, clamping outside endpoints. `textToAudio()` returns
  `std::nullopt` outside the mapped range and interpolates inside.
  `audioInterval()` returns the bracketing anchors.

```cpp
SyncMap map = sync.syncMap(/*includeTentative=*/true);
auto pos = map.audioToText(42.5);       // optional<TextPosition>
auto t = map.textToAudio(*pos);         // optional<double>
```

## Persistence (`SyncStore`)

- `TranscriptStore`: caches transcripts keyed by
  `contentHash|model|language|optionsHash` (chunk times intentionally excluded
  so identical audio can be reused at a different offset). Segment/word times
  are stored relative to chunk start and rebased on load.
- `CoverageStore`: tracks `Processed`/`Failed`/`Unresolved` ranges per
  algorithm/model version with retry count and error text. `isCovered()`
  checks exact range containment; `missingRanges()` lists chunk-aligned gaps;
  `state()`/`setState()` persist arbitrary processing checkpoints (e.g.
  orchestrator invalidation signatures).
- All stores use the shared `BookStore` lock and short SQL statements.

## Alignment (`Aligner` + `SyncService`)

`SyncService::alignTranscript(transcript, config)`:

1. Flattens transcript tokens; marks no-speech/empty chunks processed and
   returns without an anchor.
2. Predicts the expected text token at the target audio time (chunk start +
   nominal anchor cadence) from the previous anchor and measured tokens/second
   (falling back to text-length fraction or `defaultTokensPerSecond`).
3. Opens a bounded text token window around the prediction, expanding
   geometrically up to `maxWindowExpansions`; only if still unaccepted and
   `allowGlobalFallback` is true, runs a rare whole-book fallback.
4. `Aligner::align()` seeds candidate diagonals from matching tokens (weighted
   by token rarity), plus a prediction diagonal, and refines each with a banded
   semi-global DP allowing substitutions, ASR insertions and missing words.
   It picks the matched pair closest to the target time, computes confidence
   from matched-token fraction, alignment score and margin over the
   second-best candidate, adjusted for drift from the expected token, and
   chooses `Confirmed`/`Tentative` using thresholds.
5. `AnchorStore::addAnchor()` validates monotonicity and persists the anchor;
   success marks the chunk `Processed`, low-confidence/failed attempts mark it
   `Unresolved` (or `Failed` in the pipeline) so work is retried/inspectable.

Important `AlignmentConfig` fields: `nominalAnchorSeconds`, `baseWindowTokens`,
`bandWidth`, `maxCandidates`, `confirmedThreshold`, `tentativeThreshold`,
`maxWindowExpansions`, `allowGlobalFallback`, `algorithmVersion`,
`modelVersion`.

## `SentenceIndex`

Built from `text_nodes` of kind `Sentence` with token/display spans. Supports
binary-search lookups: `forToken(globalToken)`, `forDisplayOffset(byteOffset)`,
`snapToken(globalToken)` (returns the sentence's first token). Rebuild after
text re-import; `SyncOrchestrator` caches one per book.

## Usage sketch

```cpp
BookStore store("books/my-book");
store.prepare();

SyncService sync(store);
AlignmentConfig cfg;
cfg.modelVersion = "ggml-tiny";
AlignmentResult result = sync.alignTranscript(transcript, cfg);

if (result.accepted) {
    auto anchors = sync.anchors().anchors();
}
auto position = sync.audioToText(60.0);
```
