# Storage Module

Header: `include/reader/Storage/BookStore.hpp`  
Implementation: `src/Storage/BookStore.cpp`

`BookStore` owns the per-book SQLite database:

```
<bookDir>/.book_cache/meta.db
```

All derived book data lives in this single database: audio file metadata, user
progress/meta, canonical text + FTS5 index, cached transcripts, anchors,
coverage ranges and processing state. The application-wide book registry is a
separate database managed by `LibraryService` in `reader_app`
(`src/App/README.md`).

## Responsibilities

- Normalize the book directory path.
- Create `.book_cache` and open `meta.db` with:
  - `PRAGMA journal_mode=WAL`
  - `PRAGMA synchronous=NORMAL`
  - `PRAGMA foreign_keys=ON`
  - `PRAGMA busy_timeout=5000`
- Apply forward schema migrations based on `PRAGMA user_version` without
  dropping legacy `files`/`book_meta` data.
- Serialize connection access through a recursive mutex; expose `lock()` and
  `db()` to storage components.
- Provide short transaction helpers: `beginWrite()`, `commit()`,
  `rollback()`.

## Schema versions

`BookStore::kCurrentSchemaVersion = 3`.

| Version | Migration adds |
| --- | --- |
| 1 | `files` (audio metadata, natural-sort `idx`), `book_meta` (key/value) |
| 2 | `text_documents`, `text_nodes`, `tokens`, FTS5 virtual table `search_fts` |
| 3 | `transcripts`, `transcript_segments`, `transcript_words`, `anchors`, `coverage`, `processing_state` |

The full column/index reference is in
[docs/database-schema.md](../../docs/database-schema.md).

Migration rules:

- Opening a newer database (`user_version > 3`) throws.
- Migrations run inside `BEGIN IMMEDIATE` and roll back on failure.
- `migrateBookStoreSchema(sqlite::database&)` is also callable by
  `AudioFilesBase` so a standalone `AudioFilesBase` and a `BookStore` always
  share the same schema.
- Database opening errors are wrapped in `std::runtime_error`; schema migration
  failures keep their `schema migration failed` message.

## Usage

```cpp
#include "reader/Storage/BookStore.hpp"

BookStore store("books/my-book");
store.prepare();                  // idempotent: opens DB and migrates

{
    auto lock = store.lock();     // recursive_mutex; hold while using db()
    store.db() << "SELECT COUNT(*) FROM files;" >> count;
}

store.beginWrite();
try {
    // batched writes...
    store.commit();
} catch (...) {
    store.rollback();
    throw;
}
```

- `BookStore` is move-only (movable, non-copyable). Most storage classes take a
  `BookStore&` and must not outlive it.
- `db()` throws if `prepare()` has not been called.
- `lock()` returns `std::unique_lock<std::recursive_mutex>`; many composed
  stores call `lock()` while already locked by `BookSession`/`TextImporter`, so
  recursive behavior is intentional.
- Do **not** hold the database lock during FFmpeg or Whisper work. Keep write
  transactions short so readers and the UI remain responsive.
- Backup/retention: each book directory is self-contained; deleting
  `.book_cache/` causes derived data to be rebuilt on next open.

## Consumers

- `AudioFilesBase` (`files`, `book_meta`)
- `TextImporter`/`TextStore` (`text_*`, `tokens`, `search_fts`)
- `AnchorStore`/`TranscriptStore`/`CoverageStore`/`SyncService` (`anchors`,
  `transcripts`, `coverage`, `processing_state`)
- `BookSession` (positions in `book_meta`, shared store to all components)
