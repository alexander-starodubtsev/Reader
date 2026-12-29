# Database Schema

Reader uses two kinds of SQLite databases:

1. **Per-book cache** at `<bookDir>/.book_cache/meta.db`, owned by `BookStore`
   (schema version 3). Contains all derived data and book-local metadata.
2. **Global library registry** at the path configured by the caller (for
   Flutter/C API, a user-data `library.db`), owned by `LibraryService`.

Both databases use SQLite with WAL journaling where opened by the application.
The per-book database is opened with `synchronous=NORMAL`,
`foreign_keys=ON` and `busy_timeout=5000`.

## Per-book schema (`BookStore`)

`BookStore::kCurrentSchemaVersion = 3`. `prepare()` creates
`.book_cache/`, opens `meta.db`, applies forward migrations transactionally and
sets `PRAGMA user_version`. Migrations never drop `files` or `book_meta`.

### Version 1 — audio metadata and progress

#### `files`

Audio file metadata, ordered by natural file order.

| Column | Type | Notes |
| --- | --- | --- |
| `id` | INTEGER PK AUTOINCREMENT | Surrogate key |
| `rel_path` | TEXT NOT NULL UNIQUE | Path relative to book directory |
| `idx` | INTEGER NOT NULL | Natural-sort order index; indexed by `files_idx` |
| `duration` | REAL NOT NULL | Seconds |
| `sample_rate` | INTEGER NOT NULL | Hz |
| `channels` | INTEGER NOT NULL | Channel count |
| `codec` | TEXT NOT NULL | Codec name |
| `bitrate` | INTEGER NOT NULL | Bits per second |
| `size` | INTEGER NOT NULL | File size in bytes |
| `mtime` | INTEGER NOT NULL | Modification time (Unix seconds) |
| `title` | TEXT NOT NULL DEFAULT '' | Tag title if available |

Index: `files_idx (idx)`.

#### `book_meta`

Key/value metadata for the book.

| Column | Type | Notes |
| --- | --- | --- |
| `key` | TEXT PRIMARY KEY | Meta key |
| `value` | TEXT NOT NULL | Value |

Used keys include:

- `position:listen`, `position:transcribe` (via `AudioFilesBase` progress keys)
- `text_content_hash`, `text_format` (written by `TextImporter`)
- `reader.text_position` (serialized text position written by `BookSession`, e.g.
  `nodeId|tokenIndex|globalTokenIndex|charOffset`)
- `position:listen` (last listening position in seconds)

### Version 2 — canonical text and FTS5 index

#### `text_documents`

Singleton row (`id = 1`) describing the imported text source.

| Column | Type | Notes |
| --- | --- | --- |
| `id` | INTEGER PK CHECK (id = 1) | Always 1 |
| `source_path` | TEXT NOT NULL DEFAULT '' | File path or `<memory>` |
| `source_format` | TEXT NOT NULL DEFAULT '' | `txt`, `fb2`, `epub` |
| `content_hash` | TEXT NOT NULL | FNV-1a hash of source bytes |
| `import_version` | INTEGER NOT NULL | Importer format version |
| `normalization_version` | INTEGER NOT NULL | `TextNormalizer::kNormalizationVersion` |
| `tokenizer_version` | INTEGER NOT NULL | `TextNormalizer::kTokenizerVersion` |
| `display_text` | TEXT NOT NULL | Canonical display text (UTF-8) |
| `node_count` | INTEGER NOT NULL | Number of nodes |
| `token_count` | INTEGER NOT NULL | Number of tokens |
| `created_at` | INTEGER NOT NULL | Unix seconds |
| `updated_at` | INTEGER NOT NULL | Unix seconds |

#### `text_nodes`

Hierarchy of document/chapter/heading/paragraph/sentence nodes in display order.

| Column | Type | Notes |
| --- | --- | --- |
| `id` | INTEGER PK AUTOINCREMENT | Node id |
| `document_id` | INTEGER NOT NULL REFERENCES text_documents(id) ON DELETE CASCADE | Owning document |
| `parent_id` | INTEGER NOT NULL DEFAULT 0 | Parent node id (0 = root) |
| `order_index` | INTEGER NOT NULL | Display order |
| `kind` | INTEGER NOT NULL | `TextNodeKind` code (0..4) |
| `depth` | INTEGER NOT NULL DEFAULT 0 | Hierarchy depth |
| `display_text` | TEXT NOT NULL | Node display text |
| `normalized_text` | TEXT NOT NULL | Normalized node text |
| `display_start` | INTEGER NOT NULL | Byte offset in canonical display text |
| `display_end` | INTEGER NOT NULL | End byte offset (exclusive) |

Indexes:

- `idx_text_nodes_doc_order (document_id, order_index)`
- `idx_text_nodes_parent (parent_id)`

#### `tokens`

Normalized token occurrences with spans.

| Column | Type | Notes |
| --- | --- | --- |
| `id` | INTEGER PK AUTOINCREMENT | Row id |
| `node_id` | INTEGER NOT NULL REFERENCES text_nodes(id) ON DELETE CASCADE | Owning node |
| `token_index` | INTEGER NOT NULL | Token index within node |
| `global_index` | INTEGER NOT NULL UNIQUE | Global token index |
| `text` | TEXT NOT NULL | Normalized token text |
| `display_start` | INTEGER NOT NULL | Byte offset into canonical display text |
| `display_end` | INTEGER NOT NULL | End byte offset (exclusive) |
| `normalized_start` | INTEGER NOT NULL DEFAULT 0 | Offset in owning node normalized text |
| `normalized_end` | INTEGER NOT NULL DEFAULT 0 | End offset |

Indexes:

- `idx_tokens_node (node_id, token_index)`
- `idx_tokens_global (global_index)`
- `idx_tokens_text (text)`

#### `search_fts`

FTS5 virtual table with one row per indexed block (heading/sentence), storing
normalized text with `tokenize='unicode61 remove_diacritics 2'`. Row ids map
back to `text_nodes` so search hits can resolve node/token/display spans.

### Version 3 — transcripts, anchors, coverage and processing state

#### `transcripts`

Cached structured transcript per content chunk and model configuration.

| Column | Type | Notes |
| --- | --- | --- |
| `id` | INTEGER PK AUTOINCREMENT | Transcript id |
| `cache_key` | TEXT NOT NULL UNIQUE | `contentHash|model|language|optionsHash` |
| `content_hash` | TEXT NOT NULL | Chunk audio content hash |
| `model` | TEXT NOT NULL | Model version |
| `language` | TEXT NOT NULL | Language code |
| `options_hash` | TEXT NOT NULL | Decoding options hash |
| `chunk_start_seconds` | REAL NOT NULL | Chunk start (stored for reference) |
| `chunk_end_seconds` | REAL NOT NULL | Chunk end (stored for reference) |
| `no_speech` | INTEGER NOT NULL DEFAULT 0 | Boolean silence/no-speech marker |
| `full_text` | TEXT NOT NULL DEFAULT '' | Concatenated segment text |
| `created_at` | INTEGER NOT NULL | Unix seconds |

#### `transcript_segments`

| Column | Type | Notes |
| --- | --- | --- |
| `id` | INTEGER PK AUTOINCREMENT | Segment id |
| `transcript_id` | INTEGER NOT NULL REFERENCES transcripts(id) ON DELETE CASCADE | Parent transcript |
| `segment_index` | INTEGER NOT NULL | Segment order |
| `start_seconds` | REAL NOT NULL | Relative to chunk start |
| `end_seconds` | REAL NOT NULL | Relative to chunk start |
| `text` | TEXT NOT NULL | Segment text |

Index: `idx_transcript_segments_transcript (transcript_id, segment_index)`.

#### `transcript_words`

| Column | Type | Notes |
| --- | --- | --- |
| `id` | INTEGER PK AUTOINCREMENT | Word id |
| `segment_id` | INTEGER NOT NULL REFERENCES transcript_segments(id) ON DELETE CASCADE | Parent segment |
| `word_index` | INTEGER NOT NULL | Word order in segment |
| `start_seconds` | REAL NOT NULL | Relative to chunk start |
| `end_seconds` | REAL NOT NULL | Relative to chunk start |
| `text` | TEXT NOT NULL | Word text |
| `confidence` | REAL NOT NULL DEFAULT 0 | Confidence in `[0,1]` |

Index: `idx_transcript_words_segment (segment_id, word_index)`.

#### `anchors`

Persisted audio-to-text anchors.

| Column | Type | Notes |
| --- | --- | --- |
| `id` | INTEGER PK AUTOINCREMENT | Anchor id |
| `audio_seconds` | REAL NOT NULL | Absolute book time |
| `node_id` | INTEGER NOT NULL | Text node id |
| `token_index` | INTEGER NOT NULL | Token index in node (-1 at boundary) |
| `global_token_index` | INTEGER NOT NULL | Global token index |
| `char_offset` | INTEGER NOT NULL | Byte offset in display text |
| `confidence` | REAL NOT NULL | Confidence score |
| `status` | TEXT NOT NULL CHECK IN ('tentative','confirmed','rejected') | Anchor status |
| `algorithm_version` | INTEGER NOT NULL DEFAULT 1 | Alignment algorithm version |
| `model_version` | TEXT NOT NULL DEFAULT '' | Model version |
| `created_at` | INTEGER NOT NULL | Unix seconds |
| `updated_at` | INTEGER NOT NULL | Unix seconds |

Indexes:

- `idx_anchors_audio (audio_seconds)`
- `idx_anchors_text (global_token_index, char_offset)`

#### `coverage`

Processed/failed/unresolved audio ranges for sync scheduling.

| Column | Type | Notes |
| --- | --- | --- |
| `id` | INTEGER PK AUTOINCREMENT | Row id |
| `range_start` | REAL NOT NULL | Start seconds |
| `range_end` | REAL NOT NULL | End seconds |
| `status` | TEXT NOT NULL CHECK IN ('processed','failed','unresolved') | Coverage status |
| `algorithm_version` | INTEGER NOT NULL DEFAULT 1 | Algorithm version |
| `model_version` | TEXT NOT NULL DEFAULT '' | Model version |
| `retry_count` | INTEGER NOT NULL DEFAULT 0 | Retry counter |
| `error` | TEXT NOT NULL DEFAULT '' | Failure detail |
| `updated_at` | INTEGER NOT NULL | Unix seconds |

Constraint/index: `UNIQUE(range_start, range_end)`, index
`idx_coverage_range (range_start, range_end)`.

#### `processing_state`

| Column | Type | Notes |
| --- | --- | --- |
| `key` | TEXT PRIMARY KEY | State key |
| `value` | TEXT NOT NULL | Serialized value |

Used by `SyncOrchestrator` for invalidation signatures
(`audioFingerprint|model|languages|textHash`) and arbitrary checkpoints.

## Migration rules

- Opening a database whose `PRAGMA user_version` is greater than 3 throws.
- Migrations run sequentially inside `BEGIN IMMEDIATE`; each migration creates
  tables/indexes idempotently with `IF NOT EXISTS`, then sets
  `PRAGMA user_version`. Any failure rolls back and rethrows with a
  `schema migration failed` message.
- `migrateBookStoreSchema(sqlite::database&)` is shared by `BookStore` and the
  standalone `AudioFilesBase` path so both always produce the same schema.
- Schema changes require bumping `BookStore::kCurrentSchemaVersion` and adding
  a new migration; keep migrations forward-only and non-destructive to
  `files`/`book_meta`.

## Global library registry schema

`LibraryService` creates and migrates its own database (schema version 1) with
a single `books` table:

| Column | Type | Notes |
| --- | --- | --- |
| `id` | INTEGER PRIMARY KEY AUTOINCREMENT | Book id |
| `book_dir` | TEXT NOT NULL UNIQUE | Normalized absolute book directory |
| `title` | TEXT NOT NULL DEFAULT '' | Display title |
| `author` | TEXT NOT NULL DEFAULT '' | Author |
| `text_path` | TEXT NOT NULL DEFAULT '' | Absolute path to imported text source |
| `text_format` | TEXT NOT NULL DEFAULT '' | Format hint (`txt`/`fb2`/`epub`) |
| `added_at` | INTEGER NOT NULL | Unix seconds |
| `last_opened_at` | INTEGER NOT NULL DEFAULT 0 | Unix seconds |

`addBook()` normalizes and verifies the directory and updates metadata for an
existing path. `setTextSource()` resolves relative paths against `bookDir` and
infers format from the extension when omitted. `touchOpened()` updates
`last_opened_at`; `listBooks()` orders by `last_opened_at` then `added_at`
descending.

## Cache lifecycle

- `.book_cache/` is derived state and may be deleted to force a full rebuild.
- Book content identity is tracked by `text_content_hash` (text) and audio file
  metadata/fingerprint (`files` rows; orchestrator invalidation signature in
  `processing_state`).
- Cached transcripts are keyed without chunk start times, so the same source
  chunk can be reused; loading rebases segment/word times to the stored chunk
  offset.
- `TranscriptStore`, `AnchorStore` and `CoverageStore` provide targeted clearing
  for full re-sync; `SyncOrchestrator` invalidates all three when the signature
  changes.
