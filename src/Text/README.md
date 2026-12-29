# Text Module

Header prefix: `include/reader/Text/`

Responsibilities:

- Represent a book as a canonical hierarchy (`document -> paragraph/heading ->
  sentence`) with a display text and a parallel normalized token stream.
- Normalize/tokenize text consistently for import, FTS5 search and ASR alignment.
- Import TXT, FB2 and EPUB sources atomically into SQLite.
- Provide fast FTS5 search with paging, snippets, prefix/phrase queries and
  occurrence mapping back to display byte offsets.

## Files

| File | Contents |
| --- | --- |
| `TextModel.hpp` | `TextNodeKind`, `TextDocument`, `TextNode`, `TextToken`, `TextPosition`, `SearchOptions`, `SearchHit`, `SearchResult` |
| `TextNormalizer.hpp/.cpp` | Display normalization, analysis/tokenization, folding, content hashing |
| `TextImporter.hpp/.cpp` | TXT/FB2/EPUB parsing + transactional persistence + FTS indexing |
| `TextStore.hpp/.cpp` | Read queries, token lookup, FTS5 search |

## Canonical model

- `TextDocument` is a singleton row (`id = 1`) describing source path/format,
  content hash, algorithm versions, display byte length and counts.
- `TextNode` kinds: `Document(0)`, `Chapter(1)`, `Heading(2)`, `Paragraph(3)`,
  `Sentence(4)`. Paragraphs are not indexed directly; headings and sentences
  are FTS5 documents. Each node stores `displayText`, `normalizedText` and
  `displayStart`/`displayEnd` byte offsets into the canonical display text.
- `TextToken` records normalized tokens with `nodeId`, `tokenIndex`,
  `globalIndex`, display byte span and normalized byte span.
- `TextPosition` combines node/token/global-token/display-offset references and
  is used by anchors and `SyncMap`.

All display offsets are **UTF-8 byte offsets** into the canonical display text
or the owning node's display text (documented per API).

## Normalization and tokenization (`TextNormalizer`)

- `normalizeDisplay()` replaces CRLF/CR with LF and strips a leading BOM.
- `analyze()` folds Latin/Cyrillic case, maps `ё -> е`, strips common
  diacritics, maps fullwidth ASCII to ASCII, treats punctuation/hyphens as
  separators, and returns `NormalizedToken{text, displayStart, displayEnd}` so
  every normalized token maps back to display byte offsets.
- `tokenize()` returns token texts; `normalize()` joins tokens with single
  spaces; `normalizeWord()` folds one token; `contentHash()` is FNV-1a 64-bit
  lowercase hex; `isBlank()` tests whitespace-only input.
- Version constants `kNormalizationVersion`/`kTokenizerVersion` are stored on the
  document so changes can invalidate/rebuild derived data.

## Import formats (`TextImporter`)

Supported format names: `txt` (alias `text`), `fb2`, `epub`. Format detection
uses the explicit argument or the file extension.

- **TXT**: lines separated by blank lines become paragraphs; sentences are
  split at `.`, `!`, `?`, ellipsis and closing quotes/brackets, avoiding decimal
  points.
- **FB2**: minimal XML parser extracts `<title>` as headings and `<p>`, `<v>`,
  `<subtitle>` as paragraphs/subtitles; ignores `<binary>` content and decodes
  XML entities.
- **EPUB**: built-in minimal ZIP reader (stored/deflate entries via zlib) reads
  `META-INF/container.xml` → OPF manifest/spine → XHTML documents; extracts
  headings (`h1..h6`) and block elements (`p`, `li`, `blockquote`, `dt`, `dd`)
  as paragraphs, with a plain-text fallback. No network/system unzip dependency.
- Import is atomic in one SQLite transaction: replaces `text_documents`,
  `text_nodes`, `tokens`, `search_fts` and updates `book_meta`
  (`text_content_hash`, `text_format`). Re-importing identical bytes with the
  same normalization/tokenizer versions is a no-op returning
  `{unchanged=true}`.
- Parsing happens outside the DB lock; persistence acquires the lock and uses a
  transaction. Throws `std::runtime_error` on unsupported formats, malformed
  containers or I/O errors.

```cpp
TextImporter importer(store);
auto result = importer.importFile("book.epub");
auto fromMemory = importer.importText("Hello world. Second sentence.", "txt", "<memory>");
```

## Reading and search (`TextStore`)

Read helpers: `hasDocument`, `document`, `displayText`, `nodes`, `node`,
`tokensInRange(globalStart, globalEnd)` (end exclusive), `tokensForNode`,
`tokenAtGlobalIndex`, `tokenAtDisplayOffset`, `globalTokenAtDisplayOffset`,
`isIndexCurrent`.

`search(query, options)` uses FTS5 (`search_fts`) and returns `SearchResult`
with `query`, `ftsQuery`, `totalMatches`, `hasMore` and paged `SearchHit`s:

- Plain terms are AND-combined; quoted `"a phrase"` queries match phrases;
  trailing `*` or `SearchOptions::prefixLast` enables prefix matching; an
  unterminated quote throws `std::runtime_error`.
- `options.limit`/`offset` page results; `sort` chooses `TextOrder` or
  `Relevance` (BM25); `snippetRadius` controls display context bytes.
- Hits map back to `nodeId`, `tokenIndex`, `globalTokenIndex`, global display
  span, node-relative span and snippet/display text.
- `buildFtsQuery()` exposes the generated MATCH expression for tests.

Search never performs a linear substring scan of the book; the FTS index is
built during import and read with prepared SQL queries under the shared store
lock.

## Typical flow

```cpp
BookStore store("books/my-book");
store.prepare();
TextImporter(store).importFile("books/my-book/story.txt");
TextStore text(store);

SearchOptions opts;
opts.limit = 20;
opts.prefixLast = true;
auto result = text.search("sync", opts);
for (const auto& hit : result.hits) {
    auto token = text.tokenAtDisplayOffset(hit.displayStart);
}
```
