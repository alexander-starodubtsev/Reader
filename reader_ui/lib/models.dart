/// Data models decoded from `reader_capi` JSON snapshots.
library;

class LibraryBook {
  const LibraryBook({
    required this.id,
    required this.bookDir,
    required this.title,
    required this.author,
    required this.textPath,
    required this.textFormat,
    required this.addedAt,
    required this.lastOpenedAt,
  });

  final int id;
  final String bookDir;
  final String title;
  final String author;
  final String textPath;
  final String textFormat;
  final int addedAt;
  final int lastOpenedAt;

  factory LibraryBook.fromJson(Map<String, dynamic> json) => LibraryBook(
        id: (json['id'] as num?)?.toInt() ?? 0,
        bookDir: json['bookDir'] as String? ?? '',
        title: json['title'] as String? ?? '',
        author: json['author'] as String? ?? '',
        textPath: json['textPath'] as String? ?? '',
        textFormat: json['textFormat'] as String? ?? '',
        addedAt: (json['addedAt'] as num?)?.toInt() ?? 0,
        lastOpenedAt: (json['lastOpenedAt'] as num?)?.toInt() ?? 0,
      );

  String get displayTitle => title.isNotEmpty ? title : bookDir;
}

class TextPosition {
  const TextPosition({
    required this.nodeId,
    required this.tokenIndex,
    required this.globalTokenIndex,
    required this.charOffset,
  });

  final int nodeId;
  final int tokenIndex;
  final int globalTokenIndex;
  final int charOffset;

  factory TextPosition.fromJson(Map<String, dynamic> json) => TextPosition(
        nodeId: (json['nodeId'] as num?)?.toInt() ?? -1,
        tokenIndex: (json['tokenIndex'] as num?)?.toInt() ?? -1,
        globalTokenIndex: (json['globalTokenIndex'] as num?)?.toInt() ?? -1,
        charOffset: (json['charOffset'] as num?)?.toInt() ?? 0,
      );
}

class BookDocumentInfo {
  const BookDocumentInfo({
    required this.sourcePath,
    required this.sourceFormat,
    required this.contentHash,
    required this.nodeCount,
    required this.tokenCount,
    required this.displayLength,
    required this.updatedAt,
  });

  final String sourcePath;
  final String sourceFormat;
  final String contentHash;
  final int nodeCount;
  final int tokenCount;
  final int displayLength;
  final int updatedAt;

  factory BookDocumentInfo.fromJson(Map<String, dynamic> json) =>
      BookDocumentInfo(
        sourcePath: json['sourcePath'] as String? ?? '',
        sourceFormat: json['sourceFormat'] as String? ?? '',
        contentHash: json['contentHash'] as String? ?? '',
        nodeCount: (json['nodeCount'] as num?)?.toInt() ?? 0,
        tokenCount: (json['tokenCount'] as num?)?.toInt() ?? 0,
        displayLength: (json['displayLength'] as num?)?.toInt() ?? 0,
        updatedAt: (json['updatedAt'] as num?)?.toInt() ?? 0,
      );
}

class BookInfo {
  const BookInfo({
    required this.bookId,
    required this.bookDir,
    required this.title,
    required this.author,
    required this.hasText,
    required this.hasAudio,
    required this.duration,
    required this.audioPosition,
    required this.textPosition,
    required this.document,
    required this.anchorCount,
    this.language = '',
    this.languageSource = '',
  });

  final int bookId;
  final String bookDir;
  final String title;
  final String author;
  final bool hasText;
  final bool hasAudio;
  final double duration;
  final double audioPosition;
  final TextPosition? textPosition;
  final BookDocumentInfo? document;
  final int anchorCount;
  final String language;
  final String languageSource;

  factory BookInfo.fromJson(Map<String, dynamic> json) => BookInfo(
        bookId: (json['bookId'] as num?)?.toInt() ?? 0,
        bookDir: json['bookDir'] as String? ?? '',
        title: json['title'] as String? ?? '',
        author: json['author'] as String? ?? '',
        hasText: json['hasText'] as bool? ?? false,
        hasAudio: json['hasAudio'] as bool? ?? false,
        duration: (json['duration'] as num?)?.toDouble() ?? 0,
        audioPosition: (json['audioPosition'] as num?)?.toDouble() ?? 0,
        textPosition: json['textPosition'] is Map<String, dynamic>
            ? TextPosition.fromJson(
                json['textPosition'] as Map<String, dynamic>)
            : null,
        document: json['document'] is Map<String, dynamic>
            ? BookDocumentInfo.fromJson(
                json['document'] as Map<String, dynamic>)
            : null,
        anchorCount: (json['anchorCount'] as num?)?.toInt() ?? 0,
        language: json['language'] as String? ?? '',
        languageSource: json['languageSource'] as String? ?? '',
      );
}

/// Result of multi-sample language detection for a book.
class LanguageDetectionInfo {
  const LanguageDetectionInfo({
    required this.language,
    required this.determined,
    required this.agreement,
    required this.samplesAnalyzed,
    this.languageSource = '',
  });

  const LanguageDetectionInfo.undetermined()
      : language = '',
        determined = false,
        agreement = 0,
        samplesAnalyzed = 0,
        languageSource = '';

  final String language;
  final bool determined;
  final double agreement;
  final int samplesAnalyzed;
  final String languageSource;

  factory LanguageDetectionInfo.fromJson(Map<String, dynamic> json) =>
      LanguageDetectionInfo(
        language: json['language'] as String? ?? '',
        determined: json['determined'] as bool? ?? false,
        agreement: (json['agreement'] as num?)?.toDouble() ?? 0,
        samplesAnalyzed: (json['samplesAnalyzed'] as num?)?.toInt() ?? 0,
        languageSource: json['languageSource'] as String? ?? '',
      );
}

enum TextNodeKind {
  document(0),
  chapter(1),
  heading(2),
  paragraph(3),
  sentence(4);

  const TextNodeKind(this.code);
  final int code;

  static TextNodeKind fromCode(int code) => TextNodeKind.values.firstWhere(
        (kind) => kind.code == code,
        orElse: () => TextNodeKind.sentence,
      );
}

class TextBlockNode {
  const TextBlockNode({
    required this.id,
    required this.parentId,
    required this.orderIndex,
    required this.kind,
    required this.kindName,
    required this.depth,
    required this.displayStart,
    required this.displayEnd,
    required this.text,
  });

  final int id;
  final int parentId;
  final int orderIndex;
  final TextNodeKind kind;
  final String kindName;
  final int depth;
  final int displayStart;
  final int displayEnd;
  final String text;

  bool get isHeading => kind == TextNodeKind.heading;

  factory TextBlockNode.fromJson(Map<String, dynamic> json) => TextBlockNode(
        id: (json['id'] as num?)?.toInt() ?? 0,
        parentId: (json['parentId'] as num?)?.toInt() ?? 0,
        orderIndex: (json['orderIndex'] as num?)?.toInt() ?? 0,
        kind: TextNodeKind.fromCode((json['kind'] as num?)?.toInt() ?? 3),
        kindName: json['kindName'] as String? ?? '',
        depth: (json['depth'] as num?)?.toInt() ?? 0,
        displayStart: (json['displayStart'] as num?)?.toInt() ?? 0,
        displayEnd: (json['displayEnd'] as num?)?.toInt() ?? 0,
        text: json['text'] as String? ?? '',
      );
}

class SearchHitInfo {
  const SearchHitInfo({
    required this.nodeId,
    required this.parentId,
    required this.tokenIndex,
    required this.globalTokenIndex,
    required this.displayStart,
    required this.displayEnd,
    required this.nodeDisplayStart,
    required this.nodeDisplayEnd,
    required this.parentRelativeStart,
    required this.parentRelativeEnd,
    required this.snippet,
    required this.displayText,
    required this.kind,
    required this.kindName,
    required this.score,
  });

  final int nodeId;
  final int parentId;
  final int tokenIndex;
  final int globalTokenIndex;
  final int displayStart;
  final int displayEnd;
  final int nodeDisplayStart;
  final int nodeDisplayEnd;
  final int parentRelativeStart;
  final int parentRelativeEnd;
  final String snippet;
  final String displayText;
  final TextNodeKind kind;
  final String kindName;
  final double score;

  factory SearchHitInfo.fromJson(Map<String, dynamic> json) => SearchHitInfo(
        nodeId: (json['nodeId'] as num?)?.toInt() ?? 0,
        parentId: (json['parentId'] as num?)?.toInt() ?? 0,
        tokenIndex: (json['tokenIndex'] as num?)?.toInt() ?? -1,
        globalTokenIndex: (json['globalTokenIndex'] as num?)?.toInt() ?? -1,
        displayStart: (json['displayStart'] as num?)?.toInt() ?? 0,
        displayEnd: (json['displayEnd'] as num?)?.toInt() ?? 0,
        nodeDisplayStart: (json['nodeDisplayStart'] as num?)?.toInt() ?? 0,
        nodeDisplayEnd: (json['nodeDisplayEnd'] as num?)?.toInt() ?? 0,
        parentRelativeStart:
            (json['parentRelativeStart'] as num?)?.toInt() ?? 0,
        parentRelativeEnd: (json['parentRelativeEnd'] as num?)?.toInt() ?? 0,
        snippet: json['snippet'] as String? ?? '',
        displayText: json['displayText'] as String? ?? '',
        kind: TextNodeKind.fromCode((json['kind'] as num?)?.toInt() ?? 4),
        kindName: json['kindName'] as String? ??
            TextNodeKind.fromCode((json['kind'] as num?)?.toInt() ?? 4)
                .name,
        score: (json['score'] as num?)?.toDouble() ?? 0,
      );
}

class SearchResponseInfo {
  const SearchResponseInfo({
    required this.query,
    required this.ftsQuery,
    required this.totalMatches,
    required this.hasMore,
    required this.hits,
  });

  final String query;
  final String ftsQuery;
  final int totalMatches;
  final bool hasMore;
  final List<SearchHitInfo> hits;

  factory SearchResponseInfo.fromJson(Map<String, dynamic> json) =>
      SearchResponseInfo(
        query: json['query'] as String? ?? '',
        ftsQuery: json['ftsQuery'] as String? ?? '',
        totalMatches: (json['totalMatches'] as num?)?.toInt() ?? 0,
        hasMore: json['hasMore'] as bool? ?? false,
        hits: ((json['hits'] as List?) ?? const [])
            .whereType<Map<String, dynamic>>()
            .map(SearchHitInfo.fromJson)
            .toList(),
      );
}

class PlaybackInfo {
  const PlaybackInfo({
    required this.state,
    required this.position,
    required this.duration,
    required this.hasAudio,
  });

  final String state;
  final double position;
  final double duration;
  final bool hasAudio;

  bool get isPlaying => state == 'playing';

  factory PlaybackInfo.fromJson(Map<String, dynamic> json) => PlaybackInfo(
        state: json['state'] as String? ?? 'stopped',
        position: (json['position'] as num?)?.toDouble() ?? 0,
        duration: (json['duration'] as num?)?.toDouble() ?? 0,
        hasAudio: json['hasAudio'] as bool? ?? false,
      );
}

class SyncSentence {
  const SyncSentence({
    required this.id,
    required this.parentId,
    required this.kind,
    required this.displayStart,
    required this.displayEnd,
    required this.relativeStart,
    required this.relativeEnd,
    required this.text,
  });

  final int id;
  final int parentId;
  final TextNodeKind kind;
  final int displayStart;
  final int displayEnd;
  final int relativeStart;
  final int relativeEnd;
  final String text;

  factory SyncSentence.fromJson(Map<String, dynamic> json) => SyncSentence(
        id: (json['id'] as num?)?.toInt() ?? 0,
        parentId: (json['parentId'] as num?)?.toInt() ?? 0,
        kind: TextNodeKind.fromCode((json['kind'] as num?)?.toInt() ?? 4),
        displayStart: (json['displayStart'] as num?)?.toInt() ?? 0,
        displayEnd: (json['displayEnd'] as num?)?.toInt() ?? 0,
        relativeStart: (json['relativeStart'] as num?)?.toInt() ?? 0,
        relativeEnd: (json['relativeEnd'] as num?)?.toInt() ?? 0,
        text: json['text'] as String? ?? '',
      );
}

class SyncSnapshot {
  const SyncSnapshot({
    required this.audioSeconds,
    required this.position,
    required this.sentence,
    required this.anchorCount,
    required this.duration,
    required this.hasAudio,
  });

  final double audioSeconds;
  final TextPosition? position;
  final SyncSentence? sentence;
  final int anchorCount;
  final double duration;
  final bool hasAudio;

  factory SyncSnapshot.fromJson(Map<String, dynamic> json) => SyncSnapshot(
        audioSeconds: (json['audioSeconds'] as num?)?.toDouble() ?? 0,
        position: json['position'] is Map<String, dynamic>
            ? TextPosition.fromJson(json['position'] as Map<String, dynamic>)
            : null,
        sentence: json['sentence'] is Map<String, dynamic>
            ? SyncSentence.fromJson(json['sentence'] as Map<String, dynamic>)
            : null,
        anchorCount: (json['anchorCount'] as num?)?.toInt() ?? 0,
        duration: (json['duration'] as num?)?.toDouble() ?? 0,
        hasAudio: json['hasAudio'] as bool? ?? false,
      );
}

class SyncProgressInfo {
  const SyncProgressInfo({
    required this.state,
    required this.coveredSeconds,
    required this.totalSeconds,
    required this.fraction,
    required this.complete,
    required this.pendingJobs,
  });

  const SyncProgressInfo.unavailable()
      : state = 'unavailable',
        coveredSeconds = 0,
        totalSeconds = 0,
        fraction = 0,
        complete = false,
        pendingJobs = 0;

  final String state;
  final double coveredSeconds;
  final double totalSeconds;
  final double fraction;
  final bool complete;
  final int pendingJobs;

  bool get isWorking => state == 'working';
  bool get isComplete => state == 'complete';
  bool get isDegraded => state == 'degraded';

  factory SyncProgressInfo.fromJson(Map<String, dynamic> json) =>
      SyncProgressInfo(
        state: json['state'] as String? ?? 'unavailable',
        coveredSeconds: (json['coveredSeconds'] as num?)?.toDouble() ?? 0,
        totalSeconds: (json['totalSeconds'] as num?)?.toDouble() ?? 0,
        fraction: (json['fraction'] as num?)?.toDouble() ?? 0,
        complete: json['complete'] as bool? ?? false,
        pendingJobs: (json['pendingJobs'] as num?)?.toInt() ?? 0,
      );
}

class JobStats {
  const JobStats({
    required this.pending,
    required this.running,
    required this.workers,
    required this.activeBook,
  });

  final int pending;
  final int running;
  final int workers;
  final String activeBook;

  bool get busy => pending > 0 || running > 0;

  factory JobStats.fromJson(Map<String, dynamic> json) => JobStats(
        pending: (json['pending'] as num?)?.toInt() ?? 0,
        running: (json['running'] as num?)?.toInt() ?? 0,
        workers: (json['workers'] as num?)?.toInt() ?? 0,
        activeBook: json['activeBook'] as String? ?? '',
      );
}
