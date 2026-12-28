# Reader Documentation

This directory contains the architecture, API, database and workflow
documentation for Reader. Module-specific implementation notes live next to the
code as `README.md` files (see `src/`); this page is the index for the project
documentation.

## Start here

- [Architecture overview](architecture.md) — layers, modules, data flow,
  threading and persistence model.
- [Development guide](DEVELOPMENT.md) — fresh checkout setup, building, tests,
  quality checks and documentation generation.
- [C++ API reference](api-reference.md) — public types and usage by module,
  with links into the generated Doxygen HTML.
- [C++ usage guide](usage.md) — end-to-end examples for import, search,
  synchronization, background work and playback.
- [C ABI reference](capi.md) — `reader_capi` JSON contracts and lifecycle.
- [Flutter UI](flutter-ui.md) — `reader_ui/` architecture, tests and packaging.
- [Database schema](database-schema.md) — per-book `.book_cache/meta.db` and
  library registry tables plus migrations.

## Module guides

- [Sources overview](../src/README.md)
- [Core library](../src/Core/README.md)
- [Audio](../src/Audio/README.md)
- [Storage](../src/Storage/README.md)
- [Text](../src/Text/README.md)
- [Sync](../src/Sync/README.md)
- [Application services](../src/App/README.md)
- [C API implementation](../src/Capi/README.md)
- [Public headers](../include/README.md)
- <a href="../tests/README.md">Tests</a>

## Topic guides

- [Audio decoding and transcription](audio-library.md)
- [Sync organizer design](SYNC_ORCHESTRATOR.md)
- [Logging](logging.md)
- [Doxygen setup](doxygen.md)
- [Project plan and milestones](PROJECT_PLAN.md)

## Generated API documentation

Doxygen documentation is built with `just doc` and written to
`build/docs/html/index.html`. See [doxygen.md](doxygen.md) for configuration,
module groups and writing guidelines.

```bash
just doc
# open build/docs/html/index.html in a browser
```
