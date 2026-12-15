# Audio Library Documentation

## 1. Overview

This library provides tools for decoding audiobook audio files and converting speech into
text using Whisper. It supports sequential audio decoding, audio navigation, and
transcription of selected audio segments.

## 2. Usage

### 2.1. Initialization

Before using the library, include the required header file:

```cpp
#include "reader/Audio/Audio.hpp"
```

The library requires an audiobook directory containing supported audio files.

To initialize the library, create an `AudioFilesBase` instance and call `prepare()`.

Then create a `Decoder` instance to access the audiobook audio.

```cpp
const std::string bookDir = "books/my-book";

AudioFilesBase database(bookDir);
database.prepare();

Decoder decoder(database);
```

The decoder uses `AudioTarget::whisper()` by default, which provides audio in the format
required by Whisper.

To initialize the transcription component, provide the path to a Whisper model:

```cpp
const std::string modelPath =
    "external/whisper.cpp/models/ggml-tiny.bin";

AudioTranscriber transcriber(modelPath);
```

The `AudioTranscriber` loads the specified model during initialization.

### 2.2. Audio Decoding

The `Decoder` class provides methods for reading audio and navigating through an
audiobook.

Audio is returned as a `std::vector<float>` containing samples in the configured target
format.

Sequential Decoding

Use `decodeNext()` to retrieve the next portion of audio.

The method accepts the requested duration in seconds.

```cpp
auto samples = decoder.decodeNext(10.0);
```

This example retrieves the next 10 seconds of audio.

To process the entire audiobook sequentially:

```cpp
while (!decoder.finished()) {
    auto samples = decoder.decodeNext(10.0);

    if (samples.empty()) {
        break;
    }

    // Process audio samples.
}
```

The decoder automatically switches to the next audio file when the current file reaches
its end.

If less audio remains than requested, the returned vector contains only the remaining
samples.

Seeking

The decoder supports both absolute and relative positioning.

To move to a specific position in the audiobook, use `seekTo()`:

```cpp
decoder.seekTo(120.0);
```

This moves the decoder to 120 seconds from the beginning of the audiobook.

To move forward or backward relative to the current position:

```cpp
decoder.jump_forward(30.0);
decoder.jump_back(15.0);
```

Both relative positioning methods accept an optional `exact` parameter.

```cpp
decoder.seekTo(120.0, true);
decoder.seekTo(120.0, false);
```

- `true` enables exact seeking. The decoder discards samples until the requested position
is reached.
- `false` enables faster seeking to a nearby keyframe. The resulting position may differ
from the requested position.

Exact seeking is recommended when accurate audio positioning is required. Fast seeking is
suitable when approximate positioning is sufficient.

Resetting the Decoder

To return to the beginning of the audiobook:

```cpp
decoder.reset();
```

Retrieving Playback Information

The decoder provides methods for retrieving its current state.

```cpp
double position = decoder.getPosition();
double duration = decoder.totalTime();

bool finished = decoder.finished();
```

- `getPosition()` returns the current absolute position in seconds.
- `totalTime()` returns the total audiobook duration in seconds.
- `finished()` indicates whether the end of the audiobook has been reached.

To retrieve the current file index and the position within that file:

```cpp
auto [fileIndex, offset] = decoder.currentFilePos();
```

The returned pair contains:

- `fileIndex` — index of the current audio file.
- `offset` — position within the current file in seconds.

If no file has been opened yet, the file index is `-1`.

### 2.3. Audio Transcription

The `AudioTranscriber` class provides speech recognition using Whisper.

It accepts audio samples in `float32` format and returns the recognized text as a
`std::string`.

Initialization

Create an `AudioTranscriber` instance by providing the path to a Whisper model.

```cpp
AudioTranscriber transcriber(
    "external/whisper.cpp/models/ggml-tiny.bin"
);
```

Transcribing Audio Samples

Use `transcribeSamples()` to transcribe audio data.

```cpp
std::vector<float> samples = decoder.decodeNext(10.0);

std::string text = transcriber.transcribeSamples(samples);

std::cout << text << std::endl;
```

The method processes the provided audio samples and returns the recognized text.

An empty input vector produces an empty string.

Transcribing Selected Audio Segments

The decoder and transcriber can be used together to transcribe specific parts of an
audiobook.

For example, to transcribe a segment starting at 120 seconds:

```cpp
decoder.seekTo(120.0);

auto samples = decoder.decodeNext(30.0);

std::string text = transcriber.transcribeSamples(samples);

std::cout << text << std::endl;
```

This example retrieves 30 seconds of audio starting at the specified position and sends
it
to Whisper.

Processing Long Audio Files

For longer recordings, audio can be processed in smaller chunks.

A 30-second chunk size is a suitable choice for Whisper processing.

```cpp
constexpr double chunkDuration = 30.0;

while (!decoder.finished()) {
    auto samples = decoder.decodeNext(chunkDuration);

    if (samples.empty()) {
        break;
    }

    std::string text = transcriber.transcribeSamples(samples);

    std::cout << text << std::endl;
}
```

Each chunk is decoded and transcribed independently.

#### Language Detection and Selection

The `AudioTranscriber` automatically detects the spoken language during the first call to
`transcribeSamples()`.

Once detected, the language is cached and reused for subsequent transcription calls. This
avoids repeated language detection when processing multiple audio segments.

You can retrieve the currently active language using `getLanguage()`.

```cpp
std::vector<float> samples = decoder.decodeNext(10.0);

std::string text = transcriber.transcribeSamples(samples);

std::string language = transcriber.getLanguage();

std::cout << "Detected language: " << language << std::endl;
std::cout << text << std::endl;
```

The language is returned as an ISO-639-1 language code, such as `"en"` or `"ru"`.

You can also manually specify the transcription language using `changeLanguage()`.

```cpp
transcriber.changeLanguage("ru");
```

After setting the language, Whisper will use the specified language for subsequent
transcription calls instead of automatically detecting it.

Language codes are case-insensitive.

To reset the language and enable automatic detection again, pass an empty string to
`changeLanguage()`:

```cpp
transcriber.changeLanguage("");
```

The language will be automatically detected again during the next call to
`transcribeSamples()` and cached for subsequent calls.

**Transcribing Selected Audio Segments**

The decoder and transcriber can be used together to transcribe specific parts of an
audiobook.

For example, to transcribe a segment starting at 120 seconds:

```cpp
decoder.seekTo(120.0);

auto samples = decoder.decodeNext(30.0);

std::string text = transcriber.transcribeSamples(samples);

std::cout << text << std::endl;
```

This example retrieves 30 seconds of audio starting at the specified position and sends
it to Whisper.

**Processing Long Audio Files**

For longer recordings, audio can be processed in smaller chunks.

A 30-second chunk size is a suitable choice for Whisper processing.

```cpp
constexpr double chunkDuration = 30.0;

while (!decoder.finished()) {
    auto samples = decoder.decodeNext(chunkDuration);

    if (samples.empty()) {
        break;
    }

    std::string text = transcriber.transcribeSamples(samples);

    std::cout << text << std::endl;
}
```

Each chunk is decoded and transcribed independently. The detected language is
automatically reused across chunks, ensuring consistent language settings throughout the
recording.

### 2.4. Complete Examples

Example 1: Audio Playback

The following example demonstrates sequential audio decoding and basic navigation.

```cpp
#include <reader/Audio/AudioFilesBase.hpp>
#include <reader/Audio/AudioTarget.hpp>
#include <reader/Audio/Decoder.hpp>

#include <iostream>
#include <vector>

int main() {
    AudioFilesBase database("books/my-book");
    database.prepare();

    Decoder decoder(database, AudioTarget::playback());

    // Decode the next 10 seconds.
    std::vector<float> samples = decoder.decodeNext(10.0);

    std::cout << "Current position: "
              << decoder.getPosition() << " seconds\n";

    // Move forward by 30 seconds.
    decoder.jump_forward(30.0);

    // Decode another 10 seconds.
    samples = decoder.decodeNext(10.0);

    // Return to the beginning.
    decoder.reset();

    return 0;
}
```

This example uses `AudioTarget::playback()`, which configures the decoder for 48 kHz
stereo audio.

The returned samples can be passed to an external audio playback system.

Example 2: Audiobook Transcription

The following example demonstrates how to transcribe an audiobook in 30-second chunks.

```cpp
#include <reader/Audio/AudioFilesBase.hpp>
#include <reader/Audio/AudioTarget.hpp>
#include <reader/Audio/AudioTranscriber.hpp>
#include <reader/Audio/Decoder.hpp>

#include <iostream>
#include <string>

int main() {
    const std::string bookDir = "books/my-book";
    const std::string modelPath =
        "external/whisper.cpp/models/ggml-tiny.bin";

    AudioFilesBase database(bookDir);
    database.prepare();

    AudioTranscriber transcriber(modelPath);
    Decoder decoder(database, AudioTarget::whisper());

    constexpr double chunkDuration = 30.0;

    while (!decoder.finished()) {
        auto samples = decoder.decodeNext(chunkDuration);

        if (samples.empty()) {
            break;
        }

        std::string text = transcriber.transcribeSamples(samples);

        std::cout << text << std::endl;
    }

    return 0;
}
```

Example 3: Resuming Transcription

The decoder can be positioned at a previously saved location, allowing transcription to
continue without processing the audiobook from the beginning.

```cpp
AudioFilesBase database("books/my-book");
database.prepare();

AudioTranscriber transcriber("models/ggml-tiny.bin");
Decoder decoder(database, AudioTarget::whisper());

// Restore the previous transcription position.
double resumePosition =
    database.loadPosition(AudioFilesBase::kKeyTranscribe);

decoder.seekTo(resumePosition);

constexpr double chunkDuration = 30.0;

while (!decoder.finished()) {
    auto samples = decoder.decodeNext(chunkDuration);

    if (samples.empty()) {
        break;
    }

    std::string text = transcriber.transcribeSamples(samples);

    std::cout << text << std::endl;

    // Save the current position.
    database.savePosition(
        AudioFilesBase::kKeyTranscribe,
        decoder.getPosition()
    );
}
```

The transcription position is stored separately from the listening position.

The example saves progress after every processed chunk. This allows transcription to
resume from the last saved position after restarting the application.

## 3. Class Reference

This section describes the public methods available in the main library components.

### 3.1. Decoder

The `Decoder` class is responsible for decoding audiobook audio and providing navigation
functionality.

Constructor

```cpp
Decoder(
    AudioFilesBase& bd,
    AudioTarget target = AudioTarget::whisper()
);
```

Creates a decoder associated with an audiobook.

Parameters:

- `bd` — initialized `AudioFilesBase` instance.
- `target` — target audio format. Defaults to `AudioTarget::whisper()`.

The referenced `AudioFilesBase` instance must remain valid throughout the lifetime of the
decoder.

Methods

| Method                                            | Description                                                           |
| ------------------------------------------------- | --------------------------------------------------------------------- |
| `decodeNext(double seconds)`                      | Decodes the next requested number of seconds. Returns audio samples. |
| `jump_forward(double seconds, bool exact = true)` | Moves forward relative to the current position.                       |
| `jump_back(double seconds, bool exact = true)`    | Moves backward relative to the current position.                      |
| `seekTo(double absSeconds, bool exact = true)`    | Moves to an absolute position in the audiobook.                       |
| `reset()`                                         | Returns to the beginning of the audiobook.                            |
| `finished()`                                      | Checks whether the end of the audiobook has been reached.             |
| `getPosition()`                                   | Returns the current absolute position in seconds.                     |
| `totalTime()`                                     | Returns the total audiobook duration in seconds.                      |
| `currentFilePos()`                                | Returns the current file index and relative position.                 |

Destructor and Copying

The decoder supports move construction and move assignment.

Copy construction and copy assignment are disabled.

### 3.2. AudioTranscriber

The `AudioTranscriber` class provides speech recognition using Whisper.

Constructor

```cpp
explicit AudioTranscriber(const std::string& modelPath);
```

Initializes the Whisper model.

Parameters:

- `modelPath` — path to the Whisper model file.

Throws `std::runtime_error` if the model cannot be initialized.

Methods

| Method                                                 | Description                                                             |
| ------------------------------------------------------ | ----------------------------------------------------------------------- |
| `transcribeSamples(const std::vector<float>& samples)` | Transcribes audio samples and returns the recognized text as a string. |

Destructor and Copying

The class manages Whisper resources automatically.

Copy construction and copy assignment are disabled.

### 3.3. AudioTarget

The `AudioTarget` structure defines the output audio format used by `Decoder`.

It contains three parameters:

| Parameter    | Description               |
| ------------ | ------------------------- |
| `sampleRate` | Audio sample rate in Hz.  |
| `channels`   | Number of audio channels. |
| `format`     | Audio sample format.      |

Supported Sample Formats

| Format | Description                          |
| ------ | ------------------------------------ |
| `F32`  | 32-bit floating-point audio samples. |
| `S16`  | 16-bit signed integer audio samples. |

The current `Decoder` implementation supports only `F32`.

Predefined Configurations

| Method                    | Sample Rate | Channels | Format |
| ------------------------- | ----------- | -------- | ------ |
| `AudioTarget::whisper()`  | 16000 Hz    | 1        | F32    |
| `AudioTarget::playback()` | 48000 Hz    | 2        | F32    |

Custom Configuration

Custom audio formats can be created by specifying the required parameters.

```cpp
AudioTarget customTarget{
    44100,
    2,
    AudioTarget::SampleFormat::F32
};

Decoder decoder(database, customTarget);
```

This example configures the decoder for 44.1 kHz stereo audio.

The sample format must be `F32` when using the current decoder implementation.

## 4. Thread Safety

The library provides different thread-safety guarantees depending on the component.

Decoder

- A single `Decoder` instance is not thread-safe.
- Each instance should be accessed from only one thread.
- Multiple independent decoder instances can operate simultaneously.
- Multiple decoders can share the same `AudioFilesBase` instance.

AudioFilesBase

- Public methods use internal synchronization.
- Multiple decoder instances can safely access the same database object through its
public
interface.

AudioTranscriber

- Thread safety is not guaranteed.
- Avoid calling methods on the same instance concurrently from multiple threads.

For parallel processing, use separate instances where appropriate and ensure that shared
resources are accessed safely.

## 5. Dependencies

The library uses the following external dependencies:

| Library     | Purpose                                                 |
| ----------- | ------------------------------------------------------- |
| FFmpeg      | Audio decoding, format conversion, and resampling.      |
| whisper.cpp | Speech recognition and transcription.                   |
| SQLite      | Storage of audiobook metadata and progress information. |
