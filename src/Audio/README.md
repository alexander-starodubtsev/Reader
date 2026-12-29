# Audio Module

Header prefix: `include/reader/Audio/`  
Public umbrella header: `include/reader/Audio/Audio.hpp`

The audio module provides three layers:

1. **`AudioFilesBase`** — metadata facade over the per-book `files` and
   `book_meta` tables. It scans the book directory, probes audio files with
   FFmpeg, sorts them naturally, and stores durations/codec info plus progress
   keys.
2. **`Decoder`** — single-threaded FFmpeg decoder/resampler that reads the
   audiobook as a continuous stream across files and converts to an
   `AudioTarget` format (float32 interleaved).
3. **`AudioTranscriber`** — thin PImpl wrapper over whisper.cpp that turns
   16 kHz mono samples into text or structured `TranscriptResult`.

## Files

| File | Contents |
| --- | --- |
| `AudioFilesBase.hpp/.cpp` | Directory scan + FFmpeg probing, metadata cache, progress/meta persistence |
| `Decoder.hpp/.cpp` | Sequential/multi-file decode, exact/inexact seek, resampling via `libswresample` |
| `AudioTranscriber.hpp/.cpp` | Whisper model lifecycle, language detection/override, plain and detailed transcription |
| `AudioTarget.hpp` | Target sample rate/channels/sample format (`whisper()`, `playback()`) |
| `FileInfo.hpp` | Per-file metadata record |

## `AudioFilesBase`

Construct with either a book directory (owns a `BookStore`) or an existing
`BookStore&` (shares one SQLite connection, preferred inside `BookSession`).

```cpp
#include "reader/Audio/Audio.hpp"

AudioFilesBase audio("books/my-book");
audio.prepare();                       // scans directory, updates files table
auto files = audio.allFiles();         // FileInfo in natural file order
double total = audio.totalSeconds();
auto [fileIdx, offset] = audio.locateByTime(123.4);
audio.savePosition(AudioFilesBase::kKeyListen, 123.4);
```

Behavior and rules:

- `prepare()` creates `.book_cache/meta.db` through `BookStore`, scans all
  supported audio extensions recursively (skipping `.book_cache`), probes new or
  changed files (size/mtime), removes missing entries, and re-indexes files with
  natural sort (`file2` before `file10`).
- Supported audio extensions include `.mp3`, `.m4a`, `.m4b`, `.aac`, `.flac`,
  `.ogg`, `.opus`, `.wav`, `.wma`, `.ape`, `.aiff`, `.aif`, `.alac`, `.mka`,
  `.wv`, `.tta`, `.dsf`, `.dff`, `.mp2`, `.mpga`, `.mp4`.
- `refresh()` re-synchronizes the database and returns whether anything changed.
  `isStale()` performs the disk comparison without writing.
- `locateByTime()` clamps to the audiobook duration and returns `{-1, 0.0}` when
  there are no files.
- Progress keys are stored as `book_meta` keys prefixed with `position:`
  (`kKeyListen = "listen"`, `kKeyTranscribe = "transcribe"`).
- All public methods lock the shared `BookStore` recursively; keep calls short
  and do not hold the lock during decoding/transcription.

Errors are reported as `std::runtime_error` (e.g. `prepare() not called`,
missing file index, FFmpeg open/probe failure).

## `Decoder`

`Decoder` owns FFmpeg format/codec/resampler state and tracks an absolute
audiobook position. It opens one file at a time, switches to the next file at
EOF, and can decode arbitrary ranges via seeking.

```cpp
Decoder decoder(audio, AudioTarget::whisper()); // 16 kHz, mono, F32
decoder.seekTo(30.0);                           // exact seek: drops samples up to target
auto samples = decoder.decodeNext(30.0);        // interleaved float samples
while (!decoder.finished()) {
    auto more = decoder.decodeNext(30.0);
}
auto [fileIndex, fileOffset] = decoder.currentFilePos();
```

- Only `AudioTarget::SampleFormat::F32` is supported; `whisper()` (16 kHz mono)
  and `playback()` (48 kHz stereo) are the predefined targets.
- `decodeNext(seconds)` returns at most the requested duration; fewer samples
  are returned at end of book. Empty vector means finished/empty book.
- `seekTo(absSeconds, exact)`:
  - `exact = true` decodes and discards samples up to the target time.
  - `exact = false` seeks to the nearest keyframe and starts from there.
- `jump_forward`/`jump_back` are relative wrappers around `seekTo`.
- Seeking past the end marks the decoder finished and positions at `totalTime()`.
- Non-finite or negative durations/targets throw `std::runtime_error`.
- **Not thread-safe**: create one `Decoder` per worker thread. Multiple decoders
  may share one `AudioFilesBase`.

## `AudioTranscriber`

```cpp
AudioTranscriber transcriber("external/whisper.cpp/models/ggml-tiny.bin");
transcriber.changeLanguage("en");                     // empty resets auto-detect
std::string plain = transcriber.transcribeSamples(samples);

TranscriptResult detailed =
    transcriber.transcribeSamplesDetailed(samples, /*chunkStartSeconds=*/30.0);
```

- Input samples must be 16 kHz mono float in `[-1, 1]`.
- The model is loaded in the constructor (throws `std::runtime_error` on
  failure); GPU/flash-attention are enabled when whisper.cpp supports it.
- Language: empty means auto-detect on the first transcription, then cached.
  `changeLanguage(code)` validates against Whisper's language table and throws
  `std::invalid_argument` for unknown codes.
- `transcribeSamplesDetailed()` requests segment and token timestamps, offsets
  all times by `chunkStartSeconds`, skips Whisper special tokens, sets
  `noSpeech` for empty/no-segment results, and fills `TranscriptWord`
  confidences. Token times are converted from centiseconds.
- **Not thread-safe**. `reader_app`'s `TranscriberPool` owns instances and
  leases one to a job at a time.

## Threading, lifetime and dependencies

| Component | Thread safety | Lifetime notes |
| --- | --- | --- |
| `AudioFilesBase` | Public methods internally synchronized via `BookStore` | Must outlive any `Decoder` using it |
| `Decoder` | Not thread-safe; one per worker | Must not outlive its `AudioFilesBase` |
| `AudioTranscriber` | Not thread-safe | Owns Whisper context; expensive to construct |

Dependencies: FFmpeg (`libavformat`, `libavcodec`, `libswresample`,
`libavutil`), SQLite (`sqlite_modern_cpp`), whisper.cpp, spdlog, `BookStore`.

See [docs/audio-library.md](../../docs/audio-library.md) for the user-facing
guide and <a href="../../tests/README.md">tests/README.md</a> for test coverage.
