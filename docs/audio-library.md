# Audio Library – Usage Guide

## Overview

The Audio Library provides a high-level interface for audio decoding, caching, and
speech-to-text transcription.

It is designed to be integrated into other application components without requiring direct
interaction with FFmpeg, SQLite, or Whisper APIs.

## Initialization

The library consists of four main classes:

- `AudioLibraryDatabase` – manages audio metadata and decoding state.
- `AudioDecoder` – discovers, decodes, and caches audio files.
- `AudioTranscriber` – provides speech-to-text functionality.
- `AudioSegmentTranscriber` – retrieves and transcribes specific audio segments.

### Example

```cpp
#include "reader/audio/AudioDecoder.hpp"
#include "reader/audio/AudioLibraryDatabase.hpp"
#include "reader/audio/AudioSegmentTranscriber.hpp"
#include "reader/audio/AudioTranscriber.hpp"

// Initialize the database.
AudioLibraryDatabase database("data/audio_library.db");

// Initialize the audio decoder.
AudioDecoder decoder("books/my-book", database);

// Initialize the transcription engine.
AudioTranscriber transcriber("models/ggml-base.bin");

// Initialize the segment transcriber.
AudioSegmentTranscriber segmentTranscriber(
    "books/my-book",
    transcriber,
    database
);
```

## Audio Preparation and Decoding

Before requesting transcription, the audio book must be registered and its files must be
processed.

Call `prepare()` to scan the directory and synchronize its contents with the database.

```cpp
decoder.prepare();
```

Decode all available audio files:

```cpp
decoder.decodeAll();
```

Alternatively, decode files individually:

```cpp
while (decoder.decodeNext()) {
    // One audio file has been decoded.
}
```

`decodeNext()` returns:

- `true` if the next audio file was successfully decoded.
- `false` if all audio files have been processed.

### Decoding Progress

The decoder provides several methods for monitoring progress.

cpp

```cpp
size_t total = decoder.totalFiles();
size_t decoded = decoder.decodedFilesCount();

int64_t samples = decoder.decodedSamples();
double seconds = decoder.decodedSeconds();

bool complete = decoder.isComplete();
```

| Method                | Description                                     |
| --------------------- | ----------------------------------------------- |
| `totalFiles()`        | Total number of audio files                     |
| `decodedFilesCount()` | Number of processed files                       |
| `decodedSamples()`    | Total number of decoded samples                 |
| `decodedSeconds()`    | Total decoded duration in seconds               |
| `isComplete()`        | Indicates whether all files have been processed |

## Audio Transcription

Use `AudioSegmentTranscriber::transcribe()` to transcribe a specific audio segment.

```cpp
TranscribeResult result = segmentTranscriber.transcribe(
    30.0,  // Start position in seconds
    15.0   // Segment duration in seconds
);
```

The example requests transcription of the audio between 30 and 45 seconds.

### Processing the Result

Always check the transcription status before accessing the result.

```cpp
switch (result.status) {
    case TranscribeStatus::Success:
        std::cout << result.text << '\n';
        break;

    case TranscribeStatus::NotDecoded:
        std::cout << "Audio is not decoded yet.\n";
        break;

    case TranscribeStatus::OutOfBounds:
        std::cout << "Requested segment is outside the book duration.\n";
        break;

    case TranscribeStatus::BookNotFound:
        std::cout << "Audio book has not been registered.\n";
        break;
}
```

### Transcription Result

`TranscribeResult` contains the following fields:

| Field              | Description                                   |
| ------------------ | --------------------------------------------- |
| `status`           | Transcription result status                   |
| `text`             | Recognized text                               |
| `decodedSeconds`   | Total duration of decoded audio               |
| `bookFullyDecoded` | Indicates whether all files have been decoded |

## Incremental Processing

The library supports transcription while audio decoding is still in progress.

This allows an application to process available audio without waiting for the entire book
to be decoded.

Example:

```cpp
double position = 0.0;
constexpr double chunkDuration = 15.0;

while (true) {
    TranscribeResult result = segmentTranscriber.transcribe(
        position,
        chunkDuration
    );

    if (result.status == TranscribeStatus::Success) {
        std::cout << result.text << '\n';
        position += chunkDuration;
    }
    else if (result.status == TranscribeStatus::NotDecoded) {
        // Wait until more audio becomes available.
    }
    else if (result.status == TranscribeStatus::OutOfBounds) {
        // End of the audio book.
        break;
    }
    else {
        // The audio book has not been registered.
        break;
    }
}
```

The application is responsible for scheduling retries when audio is not yet available.

## Audio Format

All decoded audio is converted to a common format before being cached.

| Parameter     | Value                     |
| ------------- | ------------------------- |
| Sample rate   | 16,000 Hz                 |
| Channels      | Mono                      |
| Sample format | 32-bit floating-point PCM |

## Important Notes

- Call `prepare()` before calling `decodeNext()` or `decodeAll()`.
- Call `prepare()` before requesting transcription.
- The audio directory must contain supported audio files.
- Transcription requires the requested audio segment to be decoded.
- Existing valid cache files are reused automatically.
- The transcription language is currently configured as Russian.
- The Whisper model is configured to use GPU acceleration.

## Error Handling

The library reports operational failures through standard C++ exceptions.

Wrap initialization and processing operations in `try/catch` blocks when appropriate.

cpp

```cpp
try {
    decoder.prepare();
    decoder.decodeAll();

    TranscribeResult result =
        segmentTranscriber.transcribe(0.0, 15.0);

    if (result.status == TranscribeStatus::Success) {
        std::cout << result.text << '\n';
    }
}
catch (const std::exception& e) {
    std::cerr << "Audio processing error: "
              << e.what() << '\n';
}
```
