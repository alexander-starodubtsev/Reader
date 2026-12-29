// ignore_for_file: prefer_initializing_formals

import 'dart:convert';
import 'dart:ffi';
import 'dart:io';
import 'dart:isolate';

import '../backend.dart';
import '../models.dart';
import 'capi_bindings.dart';

String _defaultLibraryDbPath() {
  final env = Platform.environment['READER_LIBRARY_DB'];
  if (env != null && env.isNotEmpty) {
    return env;
  }
  final home = Platform.environment['HOME'] ??
      Platform.environment['USERPROFILE'] ??
      Directory.current.path;
  final sep = Platform.pathSeparator;
  if (Platform.isWindows) {
    final appData = Platform.environment['APPDATA'] ?? home;
    return '$appData${sep}Reader${sep}library.db';
  }
  if (Platform.isMacOS) {
    return '$home${sep}Library${sep}Application Support${sep}Reader${sep}library.db';
  }
  return '$home$sep.local${sep}share${sep}reader${sep}library.db';
}

void _throwIfError(Map<String, Object?> result) {
  final error = result['error'];
  if (error != null) {
    throw ReaderBackendException(error.toString());
  }
}

Map<String, dynamic> _asMap(Object? value) =>
    value is Map<String, dynamic> ? value : <String, dynamic>{};

String _fileStem(String path) {
  final name = path.replaceAll('\\', '/').split('/').last;
  final dot = name.lastIndexOf('.');
  return dot > 0 ? name.substring(0, dot) : name;
}

String _fileExtension(String path) {
  final name = path.replaceAll('\\', '/').split('/').last;
  final dot = name.lastIndexOf('.');
  return dot > 0 && dot < name.length - 1
      ? name.substring(dot + 1).toLowerCase()
      : '';
}

String _stableHash(String value) {
  var hash = 0x811c9dc5;
  for (final byte in utf8.encode(value)) {
    hash ^= byte;
    hash = (hash * 0x01000193) & 0xffffffff;
  }
  return hash.toRadixString(16).padLeft(8, '0');
}

String _slug(String value) {
  final cleaned = value.toLowerCase().replaceAll(RegExp(r'[^a-z0-9]+'), '_');
  final trimmed = cleaned.replaceAll(RegExp(r'^_+|_+$'), '');
  if (trimmed.isEmpty) {
    return 'book';
  }
  return trimmed.length > 40 ? trimmed.substring(0, 40) : trimmed;
}

List<Map<String, dynamic>> _asMapList(String json) {
  final decoded = jsonDecode(json);
  if (decoded is! List) {
    return const [];
  }
  return decoded.whereType<Map<String, dynamic>>().toList();
}

/// Production backend that loads `libreader_capi` and talks to the C++ core.
///
/// Heavy calls (opening a book, loading blocks, searching, importing text) run
/// in short-lived isolates so Flutter's UI isolate stays responsive. All light
/// polling/playback calls run directly against the thread-safe engine.
class NativeBackend implements ReaderBackend {
  NativeBackend({
    String? libraryDbPath,
    String? modelPath,
    String? language,
    String? libraryPath,
    this.workerCount = 0,
    this.maxTranscribers = 1,
  })  : libraryDbPath = libraryDbPath ?? _defaultLibraryDbPath(),
        modelPath =
            modelPath ?? (Platform.environment['READER_MODEL_PATH'] ?? ''),
        language =
            language ?? (Platform.environment['READER_MODEL_LANGUAGE'] ?? ''),
        libraryPath = libraryPath ?? NativeCapi.resolveLibraryPath();

  final String libraryDbPath;
  final String modelPath;
  final String language;
  final String libraryPath;
  final int workerCount;
  final int maxTranscribers;

  NativeCapi? _capi;
  Pointer<ReaderEngineHandle>? _engine;

  NativeCapi get _native => _capi ??= NativeCapi.load(libraryPath: libraryPath);

  Pointer<ReaderEngineHandle> _ensureEngine() {
    final existing = _engine;
    if (existing != null) {
      return existing;
    }
    final created = _native.createEngine(
      libraryDbPath: libraryDbPath,
      modelPath: modelPath,
      language: language,
      workerCount: workerCount,
      maxTranscribers: maxTranscribers,
    );
    _engine = created;
    return created;
  }

  /// Destroys the native engine. Open books must be closed first.
  void dispose() {
    final engine = _engine;
    if (engine != null) {
      _capi?.destroyEngine(engine);
      _engine = null;
    }
  }

  @override
  Future<List<LibraryBook>> listBooks() async {
    final engine = _ensureEngine();
    final json = _native.libraryListJson(engine);
    return _asMapList(json).map(LibraryBook.fromJson).toList();
  }

  @override
  Future<LibraryBook> addBook(String bookDir,
      {String title = '', String author = ''}) async {
    final engine = _ensureEngine();
    final json = _native.libraryAddJson(engine, bookDir, title, author);
    return LibraryBook.fromJson(_asMap(jsonDecode(json)));
  }

  @override
  Future<LibraryBook> addTextBook(String textPath,
      {String title = '', String author = ''}) async {
    final file = File(textPath);
    if (!file.existsSync()) {
      throw ReaderBackendException('text file does not exist: $textPath');
    }
    final sourcePath = file.resolveSymbolicLinksSync();
    final format = _fileExtension(sourcePath);
    if (!const {'txt', 'fb2', 'epub'}.contains(format)) {
      throw ReaderBackendException(
        'unsupported text book format: ${format.isEmpty ? sourcePath : format}',
      );
    }

    // Text books are single files. Give each one a stable managed cache folder
    // under the library data directory so the registry still has a unique
    // book directory and the per-book cache never pollutes the source folder.
    final libraryRoot = File(libraryDbPath).parent.path;
    final sep = Platform.pathSeparator;
    final cacheDir = Directory(
      '$libraryRoot${sep}text_books$sep'
      '${_slug(_fileStem(sourcePath))}-${_stableHash(sourcePath)}',
    );
    cacheDir.createSync(recursive: true);

    final book = await addBook(
      cacheDir.path,
      title: title.isEmpty ? _fileStem(sourcePath) : title,
      author: author,
    );
    await setTextSource(book.id, sourcePath, format: format);
    final books = await listBooks();
    for (final candidate in books) {
      if (candidate.id == book.id) {
        return candidate;
      }
    }
    return book;
  }

  @override
  Future<void> updateBook(int bookId, String title, String author) async {
    final engine = _ensureEngine();
    final updated = _native.libraryUpdate(engine, bookId, title, author);
    if (updated == 0) {
      throw ReaderBackendException(_native.lastError());
    }
  }

  @override
  Future<void> setTextSource(int bookId, String textPath,
      {String format = ''}) async {
    final engine = _ensureEngine();
    final updated =
        _native.librarySetTextSource(engine, bookId, textPath, format);
    if (updated == 0) {
      throw ReaderBackendException(_native.lastError());
    }
  }

  @override
  Future<void> removeBook(int bookId) async {
    final engine = _ensureEngine();
    final removed = _native.libraryRemove(engine, bookId);
    if (removed == 0) {
      throw ReaderBackendException(_native.lastError());
    }
  }

  @override
  Future<OpenedBook> openBook(int bookId) async {
    final engine = _ensureEngine();
    final args = <String, Object?>{
      'libraryPath': libraryPath,
      'engineAddress': engine.address,
      'bookId': bookId,
      'bookDir': null,
      'title': '',
      'author': '',
    };
    final result = await Isolate.run<Map<String, Object?>>(() {
      final capi = NativeCapi.load(libraryPath: args['libraryPath'] as String);
      final enginePtr =
          Pointer<ReaderEngineHandle>.fromAddress(args['engineAddress'] as int);
      try {
        final book = args['bookId'] != null
            ? capi.bookOpen(enginePtr, args['bookId'] as int)
            : capi.bookOpenDir(
                enginePtr,
                args['bookDir'] as String? ?? '',
                args['title'] as String? ?? '',
                args['author'] as String? ?? '',
              );
        return <String, Object?>{
          'address': book.address,
          'bookId': capi.bookId(book),
        };
      } catch (error) {
        return <String, Object?>{'error': error.toString()};
      }
    });
    _throwIfError(result);
    return NativeOpenedBook(
      capi: _native,
      libraryPath: libraryPath,
      pointer: Pointer<ReaderBookHandle>.fromAddress(result['address'] as int),
      bookId: result['bookId'] as int,
    );
  }

  @override
  Future<OpenedBook> openBookDir(String bookDir,
      {String title = '', String author = ''}) async {
    final engine = _ensureEngine();
    final args = <String, Object?>{
      'libraryPath': libraryPath,
      'engineAddress': engine.address,
      'bookId': null,
      'bookDir': bookDir,
      'title': title,
      'author': author,
    };
    final result = await Isolate.run<Map<String, Object?>>(() {
      final capi = NativeCapi.load(libraryPath: args['libraryPath'] as String);
      final enginePtr =
          Pointer<ReaderEngineHandle>.fromAddress(args['engineAddress'] as int);
      try {
        final book = capi.bookOpenDir(
          enginePtr,
          args['bookDir'] as String? ?? '',
          args['title'] as String? ?? '',
          args['author'] as String? ?? '',
        );
        return <String, Object?>{
          'address': book.address,
          'bookId': capi.bookId(book),
        };
      } catch (error) {
        return <String, Object?>{'error': error.toString()};
      }
    });
    _throwIfError(result);
    return NativeOpenedBook(
      capi: _native,
      libraryPath: libraryPath,
      pointer: Pointer<ReaderBookHandle>.fromAddress(result['address'] as int),
      bookId: result['bookId'] as int,
    );
  }

  @override
  Future<List<Map<String, dynamic>>> pollEvents() async {
    final engine = _ensureEngine();
    final json = _native.pollEventsJson(engine);
    return _asMapList(json);
  }

  @override
  Future<JobStats> jobStats() async {
    final engine = _ensureEngine();
    final json = _native.jobStatsJson(engine);
    return JobStats.fromJson(_asMap(jsonDecode(json)));
  }

  @override
  Future<void> setBackgroundProcessing(bool enabled) async {
    final engine = _ensureEngine();
    _native.setBackgroundProcessing(engine, enabled);
  }
}

/// An opened book handle; mirrors the native `ReaderBook*`.
class NativeOpenedBook implements OpenedBook {
  NativeOpenedBook({
    required NativeCapi capi,
    required String libraryPath,
    required Pointer<ReaderBookHandle> pointer,
    required this.bookId,
  })  : _capi = capi,
        _libraryPath = libraryPath,
        _pointer = pointer;

  final NativeCapi _capi;
  final String _libraryPath;
  final Pointer<ReaderBookHandle> _pointer;

  @override
  final int bookId;

  bool _closed = false;

  Pointer<ReaderBookHandle> get _book {
    if (_closed) {
      throw ReaderBackendException('book handle $bookId is closed');
    }
    return _pointer;
  }

  void _ensureOk(int result) {
    if (result == 0) {
      throw ReaderBackendException(_capi.lastError());
    }
  }

  Future<Map<String, Object?>> _runJsonTask(
    String task, {
    String query = '',
    int limit = 0,
    int offset = 0,
    bool prefixLast = false,
    bool sortRelevance = false,
    String path = '',
    String format = '',
  }) {
    final address = _book.address;
    final libPath = _libraryPath;
    final args = <String, Object?>{
      'task': task,
      'address': address,
      'libraryPath': libPath,
      'query': query,
      'limit': limit,
      'offset': offset,
      'prefixLast': prefixLast,
      'sortRelevance': sortRelevance,
      'path': path,
      'format': format,
    };
    return Isolate.run<Map<String, Object?>>(() {
      final capi = NativeCapi.load(libraryPath: args['libraryPath'] as String);
      final book = Pointer<ReaderBookHandle>.fromAddress(args['address'] as int);
      try {
        final String json;
        switch (args['task'] as String) {
          case 'nodes':
            json = capi.nodesJson(book, -2, 0, 0);
            break;
          case 'search':
            json = capi.searchJson(
              book,
              args['query'] as String? ?? '',
              args['limit'] as int? ?? 50,
              args['offset'] as int? ?? 0,
              (args['prefixLast'] as bool? ?? false) ? 1 : 0,
              (args['sortRelevance'] as bool? ?? false) ? 1 : 0,
              64,
            );
            break;
          case 'detect_language':
            json = capi.detectLanguageJson(book);
            break;
          case 'import':
            json = capi.importTextFileJson(
              book,
              args['path'] as String? ?? '',
              args['format'] as String? ?? '',
            );
            break;
          default:
            throw StateError('unknown native task ${args['task']}');
        }
        return <String, Object?>{'json': json};
      } catch (error) {
        return <String, Object?>{'error': error.toString()};
      }
    });
  }

  @override
  Future<BookInfo> info() async {
    final json = _capi.bookInfoJson(_book);
    return BookInfo.fromJson(_asMap(jsonDecode(json)));
  }

  @override
  Future<LanguageDetectionInfo> detectLanguage() async {
    final result = await _runJsonTask('detect_language');
    _throwIfError(result);
    return LanguageDetectionInfo.fromJson(
        _asMap(jsonDecode(result['json'] as String)));
  }

  @override
  Future<void> setLanguage(String language) async {
    _ensureOk(_capi.setLanguage(_book, language));
  }

  @override
  Future<List<TextBlockNode>> blocks() async {
    final result = await _runJsonTask('nodes');
    _throwIfError(result);
    final list = jsonDecode(result['json'] as String) as List;
    return list
        .whereType<Map<String, dynamic>>()
        .map(TextBlockNode.fromJson)
        .toList();
  }

  @override
  Future<TextBlockNode?> node(int nodeId) async {
    final json = _capi.nodeJson(_book, nodeId);
    final decoded = jsonDecode(json);
    if (decoded is Map<String, dynamic>) {
      return TextBlockNode.fromJson(decoded);
    }
    return null;
  }

  @override
  Future<SearchResponseInfo> search(String query,
      {int limit = 50,
      int offset = 0,
      bool prefixLast = false,
      bool sortRelevance = false}) async {
    final result = await _runJsonTask(
      'search',
      query: query,
      limit: limit,
      offset: offset,
      prefixLast: prefixLast,
      sortRelevance: sortRelevance,
    );
    _throwIfError(result);
    return SearchResponseInfo.fromJson(
        _asMap(jsonDecode(result['json'] as String)));
  }

  @override
  Future<void> importTextFile(String path, {String format = ''}) async {
    final result = await _runJsonTask('import', path: path, format: format);
    _throwIfError(result);
  }

  @override
  Future<double> audioTimeForTextOffset(int displayByteOffset,
      {bool includeTentative = true}) async {
    return _capi.audioTimeForTextOffset(
        _book, displayByteOffset, includeTentative);
  }

  @override
  Future<int> requestSyncAround(double centerSeconds,
      {int chunksBehind = 1, int chunksAhead = 2, int priority = 1}) async {
    return _capi.requestSyncAround(
        _book, centerSeconds, chunksBehind, chunksAhead, priority);
  }

  @override
  Future<int> requestSyncRange(double startSeconds, double endSeconds,
      {int priority = 2}) async {
    return _capi.requestSyncRange(_book, startSeconds, endSeconds, priority);
  }

  @override
  Future<int> requestSyncAroundAudio(double audioSeconds) async {
    final result = _capi.requestSyncAroundAudio(_book, audioSeconds);
    _ensureOk(result);
    return result;
  }

  @override
  Future<int> requestSyncAt(TextPosition position) async {
    final result = _capi.requestSyncAt(
      _book,
      position.nodeId,
      position.tokenIndex,
      position.globalTokenIndex,
      position.charOffset,
    );
    _ensureOk(result);
    return result;
  }

  @override
  Future<int> setFocusText(TextPosition position) async {
    final result = _capi.setFocusText(
      _book,
      position.nodeId,
      position.tokenIndex,
      position.globalTokenIndex,
      position.charOffset,
    );
    _ensureOk(result);
    return result;
  }

  @override
  Future<int> setFocusAudio(double audioSeconds,
      {bool playing = false, double playbackRate = 1.0}) async {
    final result = _capi.setFocusAudio(
        _book, audioSeconds, playing ? 1 : 0, playbackRate);
    _ensureOk(result);
    return result;
  }

  @override
  Future<int> cancelSync() async => _capi.cancelSync(_book);

  @override
  Future<SyncProgressInfo> syncProgress() async {
    final json = _capi.syncProgressJson(_book);
    return SyncProgressInfo.fromJson(_asMap(jsonDecode(json)));
  }

  @override
  Future<SyncSnapshot> syncSnapshot(double audioSeconds,
      {bool includeTentative = true}) async {
    final json =
        _capi.syncSnapshotJson(_book, audioSeconds, includeTentative);
    return SyncSnapshot.fromJson(_asMap(jsonDecode(json)));
  }

  @override
  Future<void> play() async => _ensureOk(_capi.play(_book));

  @override
  Future<void> pause() async => _ensureOk(_capi.pause(_book));

  @override
  Future<void> togglePlayPause() async =>
      _ensureOk(_capi.togglePlayPause(_book));

  @override
  Future<void> stop() async => _ensureOk(_capi.stop(_book));

  @override
  Future<void> seek(double seconds) async =>
      _ensureOk(_capi.seek(_book, seconds));

  @override
  Future<PlaybackInfo> playback() async {
    final json = _capi.playbackJson(_book);
    return PlaybackInfo.fromJson(_asMap(jsonDecode(json)));
  }

  @override
  Future<void> saveTextPosition(TextPosition position) async {
    _ensureOk(_capi.saveTextPosition(
      _book,
      position.nodeId,
      position.tokenIndex,
      position.globalTokenIndex,
      position.charOffset,
    ));
  }

  @override
  Future<TextPosition?> loadTextPosition() async {
    final json = _capi.loadTextPositionJson(_book);
    final decoded = jsonDecode(json);
    if (decoded is Map<String, dynamic>) {
      return TextPosition.fromJson(decoded);
    }
    return null;
  }

  @override
  Future<void> saveAudioPosition(double seconds) async {
    _ensureOk(_capi.saveAudioPosition(_book, seconds));
  }

  @override
  Future<double> loadAudioPosition() async {
    return _capi.loadAudioPosition(_book);
  }

  @override
  Future<void> close() async {
    if (_closed) {
      return;
    }
    _closed = true;
    _capi.bookClose(_pointer);
  }
}
