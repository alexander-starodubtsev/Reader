import 'models.dart';

/// UI-facing backend error.
class ReaderBackendException implements Exception {
  ReaderBackendException(this.message);
  final String message;

  @override
  String toString() => message;
}

/// Backend contract consumed by the Flutter UI.
///
/// The production implementation talks to the C++ core through `reader_capi`;
/// widget tests inject an in-memory fake.
abstract class ReaderBackend {
  Future<List<LibraryBook>> listBooks();
  Future<LibraryBook> addBook(String bookDir,
      {String title = '', String author = ''});
  /// Registers a text-only book backed by a TXT, FB2 or EPUB file.
  Future<LibraryBook> addTextBook(String textPath,
      {String title = '', String author = ''});
  Future<void> updateBook(int bookId, String title, String author);
  Future<void> setTextSource(int bookId, String textPath,
      {String format = ''});
  Future<void> removeBook(int bookId);
  Future<OpenedBook> openBook(int bookId);
  Future<OpenedBook> openBookDir(String bookDir,
      {String title = '', String author = ''});
  Future<List<Map<String, dynamic>>> pollEvents();
  Future<JobStats> jobStats();
  Future<void> setBackgroundProcessing(bool enabled);
}

/// An opened book bound to the native session.
abstract class OpenedBook {
  int get bookId;

  Future<BookInfo> info();
  /// Runs multi-position language detection and persists a confident result.
  Future<LanguageDetectionInfo> detectLanguage();
  /// Sets a manual language code (empty resets to automatic detection).
  Future<void> setLanguage(String language);
  Future<List<TextBlockNode>> blocks();
  Future<TextBlockNode?> node(int nodeId);
  Future<SearchResponseInfo> search(String query,
      {int limit = 50,
      int offset = 0,
      bool prefixLast = false,
      bool sortRelevance = false});
  Future<void> importTextFile(String path, {String format = ''});
  Future<double> audioTimeForTextOffset(int displayByteOffset,
      {bool includeTentative = true});
  Future<int> requestSyncAround(double centerSeconds,
      {int chunksBehind = 1,
      int chunksAhead = 2,
      int priority = 1});
  Future<int> requestSyncRange(double startSeconds, double endSeconds,
      {int priority = 2});
  Future<int> requestSyncAroundAudio(double audioSeconds);
  Future<int> requestSyncAt(TextPosition position);
  Future<int> setFocusText(TextPosition position);
  Future<int> setFocusAudio(double audioSeconds,
      {bool playing = false, double playbackRate = 1.0});
  Future<int> cancelSync();
  Future<SyncProgressInfo> syncProgress();
  Future<SyncSnapshot> syncSnapshot(double audioSeconds,
      {bool includeTentative = true});
  Future<void> play();
  Future<void> pause();
  Future<void> togglePlayPause();
  Future<void> stop();
  Future<void> seek(double seconds);
  Future<PlaybackInfo> playback();
  Future<void> saveTextPosition(TextPosition position);
  Future<TextPosition?> loadTextPosition();
  Future<void> saveAudioPosition(double seconds);
  Future<double> loadAudioPosition();
  Future<void> close();
}
