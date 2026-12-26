# reader_ui

Flutter client for Reader — an offline audiobook + text reader with synced
highlighting and full-text search. It talks to the C++ core through
`dart:ffi` and the `reader_capi` C ABI.

See [`../docs/flutter-ui.md`](../docs/flutter-ui.md) for architecture,
environment variables, testing, and packaging notes, and
[`../docs/capi.md`](../docs/capi.md) for the native API contract.

## Quick start

```bash
# from the repository root: build the native core + C API
just test

# then in reader_ui/
export PATH=/home/alex/development/flutter/bin:$PATH
flutter pub get
flutter test

# Linux desktop (needs GTK 3 development packages)
READER_MODEL_PATH=/path/to/ggml-tiny.bin flutter run -d linux
```

Environment overrides:

- `READER_CAPI_LIB` — explicit path to `libreader_capi`
- `READER_LIBRARY_DB` — library registry SQLite path
- `READER_MODEL_PATH` — Whisper model path (empty disables sync jobs)
- `READER_MODEL_LANGUAGE` — recognition language (empty = auto-detect)
