import 'package:reader_ui/backend.dart';
import 'package:reader_ui/models.dart';

/// In-memory backend used by widget tests to drive the UI without native code.
class FakeBackend implements ReaderBackend {
  FakeBackend({List<FakeBookData> books = const []})
      : _books = {for (final book in books) book.id: book};

  final Map<int, FakeBookData> _books;
  int _nextId = 1;
  bool disposed = false;

  Map<String, dynamic>? lastEvent;
  JobStats jobs = const JobStats(
    pending: 0,
    running: 0,
    workers: 1,
    activeBook: '',
  );
  bool backgroundProcessing = true;
  String addBookDetectedLanguage = 'en';
  bool addBookDetectionDetermined = true;
  String? addBookDetectionError;

  @override
  Future<List<LibraryBook>> listBooks() async => _books.values
      .map((data) => data.toLibraryBook())
      .toList(growable: false);

  @override
  Future<LibraryBook> addBook(String bookDir,
      {String title = '', String author = ''}) async {
    final id = _nextId++;
    final data = FakeBookData(
      id: id,
      bookDir: bookDir,
      title: title.isEmpty ? bookDir.split('/').last : title,
      author: author,
      detectedLanguage: addBookDetectedLanguage,
      languageDetectionDetermined: addBookDetectionDetermined,
      languageDetectionError: addBookDetectionError,
    );
    _books[id] = data;
    return data.toLibraryBook();
  }

  @override
  Future<LibraryBook> addTextBook(String textPath,
      {String title = '', String author = ''}) async {
    final id = _nextId++;
    final name = textPath.replaceAll('\\', '/').split('/').last;
    final dot = name.lastIndexOf('.');
    final stem = dot > 0 ? name.substring(0, dot) : name;
    final format =
        dot > 0 && dot < name.length - 1 ? name.substring(dot + 1).toLowerCase() : '';
    final data = FakeBookData(
      id: id,
      bookDir: '/text-books/$id',
      title: title.isEmpty ? stem : title,
      author: author,
      textPath: textPath,
      textFormat: format,
      hasAudio: false,
    );
    _books[id] = data;
    return data.toLibraryBook();
  }

  @override
  Future<void> updateBook(int bookId, String title, String author) async {
    final data = _books[bookId];
    if (data == null) {
      throw ReaderBackendException('book $bookId not found');
    }
    data.title = title;
    data.author = author;
  }

  @override
  Future<void> setTextSource(int bookId, String textPath,
      {String format = ''}) async {
    final data = _books[bookId];
    if (data == null) {
      throw ReaderBackendException('book $bookId not found');
    }
    data.textPath = textPath;
    data.textFormat = format;
  }

  @override
  Future<void> removeBook(int bookId) async {
    _books.remove(bookId);
  }

  @override
  Future<OpenedBook> openBook(int bookId) async {
    final data = _books[bookId];
    if (data == null) {
      throw ReaderBackendException('book $bookId not found');
    }
    return FakeOpenedBook(data);
  }

  @override
  Future<OpenedBook> openBookDir(String bookDir,
      {String title = '', String author = ''}) async {
    final data = FakeBookData(
      id: _nextId++,
      bookDir: bookDir,
      title: title,
      author: author,
      detectedLanguage: addBookDetectedLanguage,
      languageDetectionDetermined: addBookDetectionDetermined,
      languageDetectionError: addBookDetectionError,
    );
    _books[data.id] = data;
    return FakeOpenedBook(data);
  }

  @override
  Future<List<Map<String, dynamic>>> pollEvents() async => const [];

  @override
  Future<JobStats> jobStats() async => jobs;

  @override
  Future<void> setBackgroundProcessing(bool enabled) async {
    backgroundProcessing = enabled;
  }
}

/// Mutable in-memory representation of one library book.
class FakeBookData {
  FakeBookData({
    required this.id,
    required this.bookDir,
    required this.title,
    required this.author,
    this.textPath = '',
    this.textFormat = '',
    List<String> paragraphs = const [],
    this.hasAudio = true,
    this.duration = 90.0,
    this.detectedLanguage = 'en',
    this.languageDetectionDetermined = true,
    this.languageDetectionError,
  })  : paragraphs = paragraphs.isNotEmpty
            ? paragraphs
            : const [
                'Alpha bravo charlie. Delta echo foxtrot.',
                'Second paragraph here.',
              ] {
    _buildBlocks();
  }

  final int id;
  final String bookDir;
  String title;
  String author;
  String textPath;
  String textFormat;
  final List<String> paragraphs;
  final bool hasAudio;
  final double duration;
  String detectedLanguage;
  bool languageDetectionDetermined;
  String? languageDetectionError;
  String language = '';
  String languageSource = '';
  int detectLanguageCalls = 0;
  int setLanguageCalls = 0;

  final List<TextBlockNode> blocks = [];
  TextPosition? textPosition;
  double audioPosition = 0;
  double playbackPosition = 0;
  String playbackState = 'stopped';
  TextPosition? overrideTextPosition;
  final List<String> savedPositions = [];
  int seekCount = 0;
  int syncRequests = 0;
  int syncAtRequests = 0;
  int focusTextRequests = 0;
  int focusAudioRequests = 0;
  int cancelSyncRequests = 0;
  SyncProgressInfo? syncProgressOverride;
  int closeCount = 0;

  void _buildBlocks() {
    var offset = 0;
    for (var i = 0; i < paragraphs.length; i++) {
      final text = paragraphs[i];
      final end = offset + text.length;
      blocks.add(TextBlockNode(
        id: 10 + i,
        parentId: 1,
        orderIndex: i,
        kind: TextNodeKind.paragraph,
        kindName: 'paragraph',
        depth: 1,
        displayStart: offset,
        displayEnd: end,
        text: text,
      ));
      offset = end + 1;
    }
  }

  LibraryBook toLibraryBook() => LibraryBook(
        id: id,
        bookDir: bookDir,
        title: title,
        author: author,
        textPath: textPath,
        textFormat: textFormat,
        addedAt: 0,
        lastOpenedAt: 0,
      );
}

class FakeOpenedBook implements OpenedBook {
  FakeOpenedBook(this.data);

  final FakeBookData data;

  @override
  int get bookId => data.id;

  @override
  Future<BookInfo> info() async => BookInfo(
        bookId: data.id,
        bookDir: data.bookDir,
        title: data.title,
        author: data.author,
        hasText: data.blocks.isNotEmpty,
        hasAudio: data.hasAudio,
        duration: data.duration,
        audioPosition: data.audioPosition,
        textPosition: data.textPosition,
        document: BookDocumentInfo(
          sourcePath: data.textPath,
          sourceFormat: data.textFormat,
          contentHash: 'hash',
          nodeCount: data.blocks.length,
          tokenCount: 12,
          displayLength: data.blocks.isEmpty ? 0 : data.blocks.last.displayEnd,
          updatedAt: 0,
        ),
        anchorCount: 1,
        language: data.language,
        languageSource: data.languageSource,
      );

  @override
  Future<LanguageDetectionInfo> detectLanguage() async {
    data.detectLanguageCalls++;
    final error = data.languageDetectionError;
    if (error != null) {
      throw ReaderBackendException(error);
    }
    if (data.languageDetectionDetermined) {
      data.language = data.detectedLanguage;
      data.languageSource = 'detected';
      return LanguageDetectionInfo(
        language: data.detectedLanguage,
        determined: true,
        agreement: 1.0,
        samplesAnalyzed: 3,
        languageSource: 'detected',
      );
    }
    return const LanguageDetectionInfo.undetermined();
  }

  @override
  Future<void> setLanguage(String language) async {
    data.setLanguageCalls++;
    data.language = language;
    data.languageSource = language.isEmpty ? '' : 'manual';
  }

  @override
  Future<List<TextBlockNode>> blocks() async => List.of(data.blocks);

  @override
  Future<TextBlockNode?> node(int nodeId) async {
    for (final block in data.blocks) {
      if (block.id == nodeId) {
        return block;
      }
    }
    return null;
  }

  @override
  Future<SearchResponseInfo> search(String query,
      {int limit = 50,
      int offset = 0,
      bool prefixLast = false,
      bool sortRelevance = false}) async {
    final hits = <SearchHitInfo>[];
    for (final block in data.blocks) {
      final index = block.text.toLowerCase().indexOf(query.toLowerCase());
      if (index < 0) {
        continue;
      }
      hits.add(SearchHitInfo(
        nodeId: block.id + 100,
        parentId: block.id,
        tokenIndex: 1,
        globalTokenIndex: 1,
        displayStart: block.displayStart + index,
        displayEnd: block.displayStart + index + query.length,
        nodeDisplayStart: block.displayStart,
        nodeDisplayEnd: block.displayEnd,
        parentRelativeStart: index,
        parentRelativeEnd: index + query.length,
        snippet: block.text,
        displayText: query,
        kind: TextNodeKind.sentence,
        kindName: 'sentence',
        score: 1,
      ));
    }
    return SearchResponseInfo(
      query: query,
      ftsQuery: query,
      totalMatches: hits.length,
      hasMore: false,
      hits: hits,
    );
  }

  @override
  Future<void> importTextFile(String path, {String format = ''}) async {
    data.textPath = path;
    data.textFormat = format;
  }

  @override
  Future<double> audioTimeForTextOffset(int displayByteOffset,
      {bool includeTentative = true}) async {
    return displayByteOffset / 10.0;
  }

  @override
  Future<int> requestSyncAround(double centerSeconds,
      {int chunksBehind = 1, int chunksAhead = 2, int priority = 1}) async {
    data.syncRequests++;
    return 1;
  }

  @override
  Future<int> requestSyncRange(double startSeconds, double endSeconds,
      {int priority = 2}) async {
    data.syncRequests++;
    return 1;
  }

  @override
  Future<int> requestSyncAroundAudio(double audioSeconds) async {
    data.syncRequests++;
    return 1;
  }

  @override
  Future<int> requestSyncAt(TextPosition position) async {
    data.syncRequests++;
    data.syncAtRequests++;
    return 1;
  }

  @override
  Future<int> setFocusText(TextPosition position) async {
    data.focusTextRequests++;
    return 1;
  }

  @override
  Future<int> setFocusAudio(double audioSeconds,
      {bool playing = false, double playbackRate = 1.0}) async {
    data.focusAudioRequests++;
    return 1;
  }

  @override
  Future<int> cancelSync() async {
    data.cancelSyncRequests++;
    return 0;
  }

  @override
  Future<SyncProgressInfo> syncProgress() async {
    final override = data.syncProgressOverride;
    if (override != null) {
      return override;
    }
    if (!data.hasAudio || data.blocks.isEmpty) {
      return const SyncProgressInfo.unavailable();
    }
    return SyncProgressInfo(
      state: 'complete',
      coveredSeconds: data.duration,
      totalSeconds: data.duration,
      fraction: 1,
      complete: true,
      pendingJobs: 0,
    );
  }

  @override
  Future<SyncSnapshot> syncSnapshot(double audioSeconds,
      {bool includeTentative = true}) async {
    final position = TextPosition(
      nodeId: 10,
      tokenIndex: 1,
      globalTokenIndex: 1,
      charOffset: 0,
    );
    const sentence = SyncSentence(
      id: 100,
      parentId: 10,
      kind: TextNodeKind.sentence,
      displayStart: 0,
      displayEnd: 32,
      relativeStart: 0,
      relativeEnd: 32,
      text: 'Alpha bravo charlie.',
    );
    return SyncSnapshot(
      audioSeconds: audioSeconds,
      position: position,
      sentence: sentence,
      anchorCount: 1,
      duration: data.duration,
      hasAudio: data.hasAudio,
    );
  }

  @override
  Future<void> play() async {
    data.playbackState = 'playing';
  }

  @override
  Future<void> pause() async {
    data.playbackState = 'paused';
  }

  @override
  Future<void> togglePlayPause() async {
    data.playbackState =
        data.playbackState == 'playing' ? 'paused' : 'playing';
  }

  @override
  Future<void> stop() async {
    data.playbackState = 'stopped';
    data.playbackPosition = 0;
  }

  @override
  Future<void> seek(double seconds) async {
    data.playbackPosition = seconds;
    data.seekCount++;
  }

  @override
  Future<PlaybackInfo> playback() async => PlaybackInfo(
        state: data.playbackState,
        position: data.playbackPosition,
        duration: data.duration,
        hasAudio: data.hasAudio,
      );

  @override
  Future<void> saveTextPosition(TextPosition position) async {
    data.textPosition = position;
    data.savedPositions.add('${position.nodeId}:${position.charOffset}');
  }

  @override
  Future<TextPosition?> loadTextPosition() async =>
      data.overrideTextPosition ?? data.textPosition;

  @override
  Future<void> saveAudioPosition(double seconds) async {
    data.audioPosition = seconds;
  }

  @override
  Future<double> loadAudioPosition() async => data.audioPosition;

  @override
  Future<void> close() async {
    data.closeCount++;
  }
}
