# Core Library (`reader_core`)

`src/Core/CMakeLists.txt` defines the static `reader_core` CMake target. It has
no source files of its own; it compiles the implementation files of the four
core modules:

- `src/Audio`: `AudioFilesBase.cpp`, `AudioTranscriber.cpp`, `Decoder.cpp`
- `src/Storage`: `BookStore.cpp`
- `src/Text`: `TextNormalizer.cpp`, `TextImporter.cpp`, `TextStore.cpp`
- `src/Sync`: `SyncMap.cpp`, `SyncStore.cpp`, `Aligner.cpp`, `SyncService.cpp`, `SentenceIndex.cpp`

It links FFmpeg, SQLite3, whisper.cpp, spdlog, `sqlite_modern_cpp` and zlib, and
publicly exports `include/` so `reader_app`, `reader_capi` and tests can include
`reader/...` headers.

`reader_core` is UI-agnostic and contains no threads of its own (except the
FFmpeg/whisper libraries it links). Synchronisation, scheduling and background
jobs live in `reader_app`.

See the module READMEs: [Audio](../Audio/README.md),
[Storage](../Storage/README.md), [Text](../Text/README.md),
[Sync](../Sync/README.md).
