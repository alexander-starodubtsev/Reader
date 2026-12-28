# Public Headers (`include/reader/`)

All headers are installed-style public includes used by the libraries, tests,
CLI and documentation. They are grouped by module:

| Directory | Module | Summary |
| --- | --- | --- |
| `App/` | `reader_app` | `JobScheduler`, `LibraryService`, `BookSession`, `Transcriber`/`TranscriberPool`, `SyncPipeline`, `SyncOrchestrator`, `PlaybackController`, `AudioOutput` |
| `Audio/` | `reader_core` | `AudioFilesBase`, `Decoder`, `AudioTranscriber`, `AudioTarget`, `FileInfo`, umbrella `Audio.hpp` |
| `Storage/` | `reader_core` | `BookStore` (per-book SQLite cache and migrations) |
| `Text/` | `reader_core` | Text model, `TextNormalizer`, `TextImporter`, `TextStore` (FTS5 search) |
| `Sync/` | `reader_core` | `Transcript`, `Anchor`, `SyncMap`, `SyncStore`, `Aligner`, `SyncService`, `SentenceIndex` |
| `Logging/` | shared header-only | `Logging::Init`/`Get` over spdlog |
| `capi/` | `reader_capi` | Stable C ABI header `reader_capi.h` |
| root | shared | `Timer.hpp` (`ScopedTimer`) |

Layering rule: `App` may depend on `Audio`/`Storage`/`Text`/`Sync`; core
modules may depend on `Storage`, `Logging` and each other only in the allowed
direction (`Text` has no dependency on `Sync`; `Sync` uses `Text`/`Storage`;
`Audio` uses `Storage`). Nothing in `reader_core` depends on `reader_app` or
the C ABI.

Each module README under `src/<Module>/README.md` documents usage, threading
and lifetime rules. Doxygen HTML is generated from these headers plus docs;
see [docs/doxygen.md](../docs/doxygen.md).
