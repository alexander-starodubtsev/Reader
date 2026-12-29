# Flutter UI (`reader_ui`)

`reader_ui/` is the cross-platform Flutter client (Android, iOS, Linux, and the
other desktop targets supported by Flutter). It talks to the C++ core only via
the stable C ABI described in [`capi.md`](capi.md).

## Status

Implemented vertical slice (G0/G1 base):

- **Library shelf** (`lib/screens/library_screen.dart`): lists books from
  `LibraryService`; adds text books and audiobooks separately; edits metadata;
  removes from the registry; refreshes; and opens the reader.
  - **Books** are TXT/FB2/EPUB files added through a native file picker, or
    discovered recursively from a selected folder and chosen from a checklist.
    Text-only books use a managed per-book cache folder under the library data
    directory and store the original text file as their text source.
  - **Audiobooks** are folders added through a native folder picker: one folder
    is one audiobook (chapter subfolders are allowed), or a folder of immediate
    audiobook subfolders can be scanned with a strict one-level structure and
    chosen from a checklist. Folder-of-audiobooks mode rejects folders that
    contain audio files directly.
  - After adding one audiobook it detects the spoken language across several
    audio positions and shows a dialog where it can be changed manually (or
    chosen when detection is undetermined); collection imports detect each
    book's language silently. The choice is persisted per book and used by sync.
- **Reader view** (`lib/screens/reader_screen.dart`): loads paragraph/heading
  blocks from `BookSession`, renders them in a virtualized `ListView`, saves
  and restores the text position, offers text import (TXT/FB2/EPUB path), and
  displays the active synced sentence highlighted via `SyncMap` snapshots.
- **Search** (`lib/widgets/search_panel.dart`): debounced FTS5 full-text search
  with snippets, paging ("Load more"), prefix and relevance toggles; selecting a
  hit jumps to its paragraph, saves the text position, and (when mapped) seeks
  audio to the corresponding time and requests high-priority sync around it.
- **Playback bar** (`lib/widgets/playback_bar.dart`): play/pause, stop, seek
  slider, elapsed/total and time-left display, orchestrator sync progress
  indicator (percent while syncing, degraded retry state, complete state),
  anchor count. Uses the core's `PlaybackController`/`NullAudioOutput` (silent,
  real-time clock) until a platform audio output adapter is added.
- **Orchestrator sync UI**: reports text/audio focus automatically, exposes a
  "Synchronize here" toolbar action (`requestSyncAt`), requests audio sync on
  seek/tap (`requestSyncAroundAudio`), and polls `reader_book_sync_progress_json`.
- **Tap-to-listen**: tapping inside a paragraph saves the text position and
  asks the core to map that display byte offset to audio time; if no mapping
  exists yet it requests orchestrator sync at that position and reports that
  gently instead of blocking.
- **Events/polling**: polls `reader_engine_poll_events_json` and refreshes
  playback/sync/job snapshots every 200 ms while the reader is open; restores
  saved audio and text positions on open and persists positions periodically
  and on exit.
- **FFI layer** (`lib/native/capi_bindings.dart`,
  `lib/native/native_backend.dart`): typed bindings, UTF-8 marshalling,
  free-on-return, isolate offloading for heavy operations, and library path
  resolution.
- **Tests**: widget tests with an in-memory fake backend
  (`test/fake_backend.dart`, `test/widget_test.dart`) plus an opt-in real FFI
  integration test (`test/native_backend_test.dart`) that drives the built
  `libreader_capi` end to end.

Not yet implemented: real platform audio output, playback speed control,
chapters drawer, annotations/bookmarks/highlights UI, persons/entities,
reading statistics/time-left from measured reading speed, settings screen
(model path/language/workers), mobile background policy, packaged native
libraries for Android/iOS/desktop, and a third-party licenses screen.

## Requirements

- Flutter SDK 3.50+ (Dart 3.14+). In this environment it is installed at
  `/home/alex/development/flutter`; add its `bin/` to `PATH`:

  ```bash
  export PATH=/home/alex/development/flutter/bin:$PATH
  ```

- A built `libreader_capi` (run `just test` or `cmake --build --preset tests`
  from the repository root first).
- `flutter pub get` in `reader_ui/` (dependencies: `material_ui`, `ffi`,
  `file_picker`).

Platform toolchains for running desktop/mobile apps: Linux desktop builds need
GTK 3 development packages (`libgtk-3-dev`, `pkg-config`, ninja, clang/cmake);
Android builds need Android Studio/SDK; iOS builds need macOS + Xcode. Widget
tests use the headless `flutter_tester` and do not require GTK.

## Running

Easiest, from the repository root (builds `reader_capi` then launches Flutter
with the right env vars):

```bash
just gui         # Flutter desktop app on Linux (READER_DEVICE overrides device)
just gui-test    # flutter test (widget + real FFI tests)
just gui-build   # flutter build linux
```

Overrides: `READER_MODEL_PATH`, `FLUTTER_BIN`, `READER_DEVICE`,
`READER_LIBRARY_DB`, `READER_MODEL_LANGUAGE`.

Or directly from `reader_ui/`:

```bash
export PATH=/home/alex/development/flutter/bin:$PATH

# Headless widget + FFI tests
flutter test

# Analyze (only style infos remain as of this slice)
flutter analyze

# Run on Linux desktop (requires GTK 3 dev packages)
READER_MODEL_PATH=/path/to/ggml-tiny.bin \
READER_LIBRARY_DB=$HOME/.local/share/reader/library.db \
  flutter run -d linux
```

Environment variables:

| Variable | Purpose |
| --- | --- |
| `READER_CAPI_LIB` | Explicit path to `libreader_capi.so`/`.dylib`/`.dll`. |
| `READER_LIBRARY_DB` | Library registry DB path (default: per-user data dir). |
| `READER_MODEL_PATH` | Whisper GGML model file; empty disables sync jobs. |
| `READER_MODEL_LANGUAGE` | Recognition language; empty = auto-detect. |

On first launch the shelf is empty. Use **Add book** to add a text book file
(TXT/FB2/EPUB) or recursively scan a folder for text books. Use **Add audiobook**
to add one audio folder (with optional chapter subfolders), or **Add audiobooks
from folder** to pick from the immediate subfolders of a collection folder. The
reader imports a registered text source automatically, and you can also import
a TXT/FB2/EPUB file from the reader toolbar.

## Layout

```
lib/
  main.dart                    app entry point (NativeBackend)
  app.dart                     Material 3 theme and root app
  backend.dart                 UI-facing backend + opened-book interfaces
  book_scanner.dart            discovers book folders/audio/text files
  directory_picker.dart        native folder picker abstraction (file_picker)
  models.dart                  JSON models for library/book/text/search/sync
  native/
    capi_bindings.dart         dart:ffi symbols, structs, typed wrapper
    native_backend.dart        production backend + isolate task runner
  screens/
    library_screen.dart        shelf grid, add/edit/remove dialogs
    reader_screen.dart         text view, sync highlight, search, playback
  widgets/
    playback_bar.dart          transport controls and progress
    search_panel.dart          debounced FTS5 search sheet
  utils/format.dart            duration formatting
test/
  fake_backend.dart            in-memory backend for widget tests
  widget_test.dart             shelf, reader, search, import, model tests
  book_scanner_test.dart       folder/extension discovery tests
  native_backend_test.dart     real C API FFI integration (skips if not built)
```

## Native packaging notes

- **Linux/desktop:** place `libreader_capi` and its dependent shared libraries
  next to the executable (`<exeDir>/lib`) or set `READER_CAPI_LIB`. The
  build-tree library has `RUNPATH`s pointing at the Conan/build dirs, which is
  fine for development but not for redistribution.
- **Android:** cross-compile the C++ core for each ABI (arm64-v8a, armeabi-v7a,
  x86_64), bundle `libreader_capi.so` and Whisper/FFmpeg libraries in the APK
  (`jniLibs`), and load via `DynamicLibrary.open('libreader_capi.so')`; FFI
  library resolution needs an Android-specific search path.
- **iOS:** static linking is typical; expose a static framework or C function
  table through `DynamicLibrary.process()`/`lookup`, and review FFmpeg LGPL
  obligations before App Store distribution (see
  [`PROJECT_PLAN.md`](PROJECT_PLAN.md)).
- Keep all Flutter/Dart dependencies permissive (BSD/MIT/Apache-2.0); the app
  remains MIT-licensed.
