# Doxygen Documentation

API documentation is generated with Doxygen from the public headers, annotated
source files and Markdown guides. The output uses the
[doxygen-awesome-css](https://github.com/jothepro/doxygen-awesome-css) theme with
dark-mode toggle, sidebar-only navigation, copy buttons, paragraph links,
interactive table of contents and tabs.

## Building

```bash
just doc
# -> build/docs/html/index.html
```

This runs CMake preset `docs` (`READER_BUILD_DOCS=ON`), which:

1. Fetches `doxygen-awesome-css` v2.5.0 with `FetchContent` (cached under
   `build/docs/_deps`).
2. Configures `docs/Doxyfile.in` into `build/docs/Doxyfile`, substituting
   `@PROJECT_VERSION@`, `@CMAKE_CURRENT_SOURCE_DIR@`,
   `@CMAKE_CURRENT_BINARY_DIR@` and `@AWESOME_CSS_DIR@`.
3. Runs `doxygen build/docs/Doxyfile` as target `docs`.

Requirements: Doxygen and optional Graphviz (`dot`) for diagrams. The generated
HTML is self-contained; open `index.html` directly or serve the directory with
any static HTTP server.

## Configuration overview (`docs/Doxyfile.in`)

- **Project:** `Reader`, brief "Document reader", version from CMake.
- **Inputs:** `include/reader`, `src` (implementation browsing), and `docs`
  Markdown guides. Module READMEs under `src/` are excluded to avoid duplicate
  page names; they are linked from [docs/README.md](README.md) and the main
  page. Tests, `external/`, `build/` and generated directories are excluded.
- **Main page:** Markdown file `docs/mainpage.md` via
  `USE_MDFILE_AS_MAINPAGE`.
- **Extraction:** documented entities only (`EXTRACT_ALL=NO`,
  `EXTRACT_PRIVATE=NO`, `EXTRACT_STATIC=NO`, `HIDE_UNDOC_* = YES`); source
  browser enabled with `REFERENCED_BY_RELATION`/`REFERENCES_RELATION` links.
- **Warnings:** `WARNINGS=YES`, `WARN_IF_UNDOCUMENTED=YES`,
  `WARN_IF_DOC_ERROR=YES`, `WARN_IF_INCOMPLETE_DOC=YES`; warnings go to the build
  log with `$file:$line: $text`.
- **Markdown:** full Markdown support, tables, fenced code blocks and
  autolinks; Javadoc-style `@brief` autobrief enabled.
- **Theme:** custom `docs/doxygen/header.html` loads doxygen-awesome scripts;
  `docs/doxygen/custom.css` adds Reader-specific tweaks on top of
  `doxygen-awesome.css`, `doxygen-awesome-sidebar-only.css` and
  `doxygen-awesome-sidebar-only-darkmode-toggle.css`.
- **Graphs:** `HAVE_DOT=YES` when Graphviz is available; call/include/
  collaboration graphs are enabled and cleaned up per run. Source browsing works
  without Graphviz.
- **Output:** HTML only under `build/docs/html`; LaTeX/XML generation disabled.

## Module groups

The generated API is organized into Doxygen groups defined in
`docs/modules.dox`:

| Group | Contents |
| --- | --- |
| `group_core_audio` | `AudioFilesBase`, `Decoder`, `AudioTranscriber`, `AudioTarget`, `FileInfo` |
| `group_core_storage` | `BookStore` and schema helpers |
| `group_core_text` | Text model, `TextNormalizer`, `TextImporter`, `TextStore` |
| `group_core_sync` | Transcripts, anchors, `SyncMap`, `SyncStore`, `Aligner`, `SyncService`, `SentenceIndex` |
| `group_app_services` | `JobScheduler`, `LibraryService`, `BookSession`, `Transcriber`/`TranscriberPool`, `SyncPipeline`, `SyncOrchestrator`, `PlaybackController` |
| `group_capi` | `reader_capi.h` C ABI declarations |
| `group_shared` | Logging and `ScopedTimer` |

Headers mark their contents with `@addtogroup <group> @{ ... @}` so every
documented class, struct, enum and free function appears under its module.

## Writing documentation comments

Conventions used in this codebase:

- Use `///` for one-line member docs and `/** ... */` for type/function blocks.
- Start type/function blocks with `@brief`; add details paragraphs when behavior
  is non-obvious. `JAVADOC_AUTOBRIEF` is on, but explicit `@brief` is preferred.
- Document parameters with `@param name`, return values with `@return`, thrown
  exceptions with `@throws`, and pre/postconditions or invariants with `@note`,
  `@warning`, `@pre`, `@post`.
- Use `@threadsafe` / `@notthreadsafe` markers in prose (thread-safety is a
  required part of the contract for every public type).
- Cross-reference related types with `@see` and inline `TypeName` autolinks.
- Put runnable usage snippets in fenced Markdown blocks or `@code`/`@endcode`;
  keep them short and compile-plausible.
- Add `@file`/`@brief` at the top of headers/source files where useful; module
  headers identify their `@addtogroup`.
- Document units, ranges and ownership explicitly (`seconds`, UTF-8 byte
  offsets, exclusive vs inclusive ranges, callee-owned vs caller-owned strings).

Example:

```cpp
/**
 * @brief Aligns a transcript result against the indexed book text.
 *
 * @param transcript Structured transcript with absolute timestamps.
 * @param config Alignment thresholds and window sizes.
 * @return Alignment outcome including confidence and persisted anchor.
 * @throws std::runtime_error If the text index or anchor database is missing.
 * @note Safe to call from worker threads; anchors are persisted atomically.
 * @see SyncMap, AnchorStore
 */
```

## Aliases

`docs/Doxyfile.in` defines convenience aliases such as `@threadsafe`,
`@notthreadsafe`, `@invariant`, `@precondition` and `@postcondition` for common
contract sections. Prefer the standard `@note`/`@warning` when a custom section
is not needed.

## Troubleshooting

- **Main page missing or warning about `docs/mainpage.md`**: ensure the file
  exists and stays listed in `INPUT`/`USE_MDFILE_AS_MAINPAGE`.
- **Warning: multiple use of page name `README`**: a Markdown file with the same
  basename was included twice; keep module READMEs excluded from `INPUT` or give
  pages explicit `@page` ids.
- **Theme assets missing**: delete `build/docs/_deps` and rerun `just doc` so
  FetchContent re-downloads doxygen-awesome-css.
- **Doxygen warnings in source files**: undocumented public members are reported
  because `WARN_IF_UNDOCUMENTED=YES`; document the header declaration or mark the
  helper internal in an anonymous namespace/private section.
