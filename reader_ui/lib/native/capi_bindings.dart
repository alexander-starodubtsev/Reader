// ignore_for_file: non_constant_identifier_names

import 'dart:ffi';
import 'dart:io';

import 'package:ffi/ffi.dart';

/// Dart exception thrown when a native Reader CAPI call reports an error.
class NativeReaderException implements Exception {
  NativeReaderException(this.message);

  final String message;

  @override
  String toString() => 'NativeReaderException: $message';
}

/// Opaque native engine handle.
final class ReaderEngineHandle extends Opaque {}

/// Opaque native opened-book handle.
final class ReaderBookHandle extends Opaque {}

/// Mirrors `ReaderEngineConfig` from `reader_capi.h`.
final class ReaderEngineConfig extends Struct {
  external Pointer<Utf8> library_db_path;
  external Pointer<Utf8> model_path;
  external Pointer<Utf8> language;
  @Int32()
  external int worker_count;
  @Int32()
  external int max_transcribers;
  @Double()
  external double chunk_seconds;
  @Int32()
  external int gate_background_on_power;
}

typedef _CapiVersionC = Uint32 Function();
typedef _CapiVersionDart = int Function();

typedef _LastErrorC = Pointer<Utf8> Function();
typedef _LastErrorDart = Pointer<Utf8> Function();

typedef _FreeC = Void Function(Pointer<Utf8>);
typedef _FreeDart = void Function(Pointer<Utf8>);

typedef _EngineCreateC = Pointer<ReaderEngineHandle> Function(
    Pointer<ReaderEngineConfig>);
typedef _EngineCreateDart = Pointer<ReaderEngineHandle> Function(
    Pointer<ReaderEngineConfig>);

typedef _EngineDestroyC = Void Function(Pointer<ReaderEngineHandle>);
typedef _EngineDestroyDart = void Function(Pointer<ReaderEngineHandle>);

typedef _EngineJsonC = Pointer<Utf8> Function(Pointer<ReaderEngineHandle>);
typedef _EngineJsonDart = Pointer<Utf8> Function(Pointer<ReaderEngineHandle>);

typedef _EngineSetFlagC = Int32 Function(Pointer<ReaderEngineHandle>, Int32);
typedef _EngineSetFlagDart = int Function(Pointer<ReaderEngineHandle>, int);

typedef _EngineSetPowerStateC = Int32 Function(
    Pointer<ReaderEngineHandle>, Int32, Int32, Int32);
typedef _EngineSetPowerStateDart = int Function(
    Pointer<ReaderEngineHandle>, int, int, int);

typedef _LibraryAddC = Pointer<Utf8> Function(
    Pointer<ReaderEngineHandle>, Pointer<Utf8>, Pointer<Utf8>, Pointer<Utf8>);
typedef _LibraryAddDart = Pointer<Utf8> Function(
    Pointer<ReaderEngineHandle>, Pointer<Utf8>, Pointer<Utf8>, Pointer<Utf8>);

typedef _LibraryUpdateC = Int32 Function(
    Pointer<ReaderEngineHandle>, Int64, Pointer<Utf8>, Pointer<Utf8>);
typedef _LibraryUpdateDart = int Function(
    Pointer<ReaderEngineHandle>, int, Pointer<Utf8>, Pointer<Utf8>);

typedef _LibrarySetTextSourceC = Int32 Function(
    Pointer<ReaderEngineHandle>, Int64, Pointer<Utf8>, Pointer<Utf8>);
typedef _LibrarySetTextSourceDart = int Function(
    Pointer<ReaderEngineHandle>, int, Pointer<Utf8>, Pointer<Utf8>);

typedef _LibraryRemoveC = Int32 Function(Pointer<ReaderEngineHandle>, Int64);
typedef _LibraryRemoveDart = int Function(Pointer<ReaderEngineHandle>, int);

typedef _BookOpenC = Pointer<ReaderBookHandle> Function(
    Pointer<ReaderEngineHandle>, Int64);
typedef _BookOpenDart = Pointer<ReaderBookHandle> Function(
    Pointer<ReaderEngineHandle>, int);

typedef _BookOpenDirC = Pointer<ReaderBookHandle> Function(
    Pointer<ReaderEngineHandle>, Pointer<Utf8>, Pointer<Utf8>, Pointer<Utf8>);
typedef _BookOpenDirDart = Pointer<ReaderBookHandle> Function(
    Pointer<ReaderEngineHandle>, Pointer<Utf8>, Pointer<Utf8>, Pointer<Utf8>);

typedef _BookCloseC = Void Function(Pointer<ReaderBookHandle>);
typedef _BookCloseDart = void Function(Pointer<ReaderBookHandle>);

typedef _BookIdC = Int64 Function(Pointer<ReaderBookHandle>);
typedef _BookIdDart = int Function(Pointer<ReaderBookHandle>);

typedef _BookJsonC = Pointer<Utf8> Function(Pointer<ReaderBookHandle>);
typedef _BookJsonDart = Pointer<Utf8> Function(Pointer<ReaderBookHandle>);

typedef _BookImportFileC = Pointer<Utf8> Function(
    Pointer<ReaderBookHandle>, Pointer<Utf8>, Pointer<Utf8>);
typedef _BookImportFileDart = Pointer<Utf8> Function(
    Pointer<ReaderBookHandle>, Pointer<Utf8>, Pointer<Utf8>);

typedef _BookSetLanguageC = Int32 Function(
    Pointer<ReaderBookHandle>, Pointer<Utf8>);
typedef _BookSetLanguageDart = int Function(
    Pointer<ReaderBookHandle>, Pointer<Utf8>);

typedef _BookImportTextC = Pointer<Utf8> Function(Pointer<ReaderBookHandle>,
    Pointer<Utf8>, Pointer<Utf8>, Pointer<Utf8>);
typedef _BookImportTextDart = Pointer<Utf8> Function(Pointer<ReaderBookHandle>,
    Pointer<Utf8>, Pointer<Utf8>, Pointer<Utf8>);

typedef _BookNodesC = Pointer<Utf8> Function(
    Pointer<ReaderBookHandle>, Int32, Int32, Int32);
typedef _BookNodesDart = Pointer<Utf8> Function(
    Pointer<ReaderBookHandle>, int, int, int);

typedef _BookNodeC = Pointer<Utf8> Function(Pointer<ReaderBookHandle>, Int64);
typedef _BookNodeDart = Pointer<Utf8> Function(Pointer<ReaderBookHandle>, int);

typedef _BookSearchC = Pointer<Utf8> Function(
    Pointer<ReaderBookHandle>,
    Pointer<Utf8>,
    Int32,
    Int32,
    Int32,
    Int32,
    Int32);
typedef _BookSearchDart = Pointer<Utf8> Function(
    Pointer<ReaderBookHandle>, Pointer<Utf8>, int, int, int, int, int);

typedef _BookTokenAtOffsetC = Pointer<Utf8> Function(
    Pointer<ReaderBookHandle>, Int64);
typedef _BookTokenAtOffsetDart = Pointer<Utf8> Function(
    Pointer<ReaderBookHandle>, int);

typedef _BookTextToAudioC = Double Function(Pointer<ReaderBookHandle>, Int64,
    Int32, Int64, Int64, Int32);
typedef _BookTextToAudioDart = double Function(
    Pointer<ReaderBookHandle>, int, int, int, int, int);

typedef _BookAudioTimeForOffsetC = Double Function(
    Pointer<ReaderBookHandle>, Int64, Int32);
typedef _BookAudioTimeForOffsetDart = double Function(
    Pointer<ReaderBookHandle>, int, int);

typedef _BookRequestSyncRangeC = Uint64 Function(
    Pointer<ReaderBookHandle>, Double, Double, Int32);
typedef _BookRequestSyncRangeDart = int Function(
    Pointer<ReaderBookHandle>, double, double, int);

typedef _BookRequestSyncAroundC = Uint64 Function(
    Pointer<ReaderBookHandle>, Double, Int32, Int32, Int32);
typedef _BookRequestSyncAroundDart = int Function(
    Pointer<ReaderBookHandle>, double, int, int, int);

typedef _BookRequestSyncAroundAudioC = Int32 Function(
    Pointer<ReaderBookHandle>, Double);
typedef _BookRequestSyncAroundAudioDart = int Function(
    Pointer<ReaderBookHandle>, double);

typedef _BookRequestSyncAtC = Int32 Function(
    Pointer<ReaderBookHandle>, Int64, Int32, Int64, Int64);
typedef _BookRequestSyncAtDart = int Function(
    Pointer<ReaderBookHandle>, int, int, int, int);

typedef _BookSetFocusTextC = Int32 Function(
    Pointer<ReaderBookHandle>, Int64, Int32, Int64, Int64);
typedef _BookSetFocusTextDart = int Function(
    Pointer<ReaderBookHandle>, int, int, int, int);

typedef _BookSetFocusAudioC = Int32 Function(
    Pointer<ReaderBookHandle>, Double, Int32, Double);
typedef _BookSetFocusAudioDart = int Function(
    Pointer<ReaderBookHandle>, double, int, double);

typedef _BookCancelSyncC = Uint64 Function(Pointer<ReaderBookHandle>);
typedef _BookCancelSyncDart = int Function(Pointer<ReaderBookHandle>);

typedef _BookSyncSnapshotC = Pointer<Utf8> Function(
    Pointer<ReaderBookHandle>, Double, Int32);
typedef _BookSyncSnapshotDart = Pointer<Utf8> Function(
    Pointer<ReaderBookHandle>, double, int);

typedef _BookSyncMapC = Pointer<Utf8> Function(
    Pointer<ReaderBookHandle>, Int32);
typedef _BookSyncMapDart = Pointer<Utf8> Function(
    Pointer<ReaderBookHandle>, int);

typedef _BookControlC = Int32 Function(Pointer<ReaderBookHandle>);
typedef _BookControlDart = int Function(Pointer<ReaderBookHandle>);

typedef _BookSeekC = Int32 Function(Pointer<ReaderBookHandle>, Double);
typedef _BookSeekDart = int Function(Pointer<ReaderBookHandle>, double);

typedef _BookSaveTextPosC = Int32 Function(Pointer<ReaderBookHandle>, Int64,
    Int32, Int64, Int64);
typedef _BookSaveTextPosDart = int Function(
    Pointer<ReaderBookHandle>, int, int, int, int);

typedef _BookSaveAudioPosC = Int32 Function(Pointer<ReaderBookHandle>, Double);
typedef _BookSaveAudioPosDart = int Function(Pointer<ReaderBookHandle>, double);

typedef _BookLoadAudioPosC = Double Function(Pointer<ReaderBookHandle>);
typedef _BookLoadAudioPosDart = double Function(Pointer<ReaderBookHandle>);

/// Thin typed wrapper around `libreader_capi` with safe UTF-8 marshalling.
class NativeCapi {
  NativeCapi._(this.libraryPath, this._lib) {
    _abiVersion = _lib.lookupFunction<_CapiVersionC, _CapiVersionDart>(
        'reader_capi_abi_version');
    _lastError =
        _lib.lookupFunction<_LastErrorC, _LastErrorDart>('reader_last_error');
    _free = _lib.lookupFunction<_FreeC, _FreeDart>('reader_free');
    _engineCreate = _lib.lookupFunction<_EngineCreateC, _EngineCreateDart>(
        'reader_engine_create');
    _engineDestroy = _lib.lookupFunction<_EngineDestroyC, _EngineDestroyDart>(
        'reader_engine_destroy');
    _jobStats = _lib.lookupFunction<_EngineJsonC, _EngineJsonDart>(
        'reader_engine_job_stats_json');
    _pollEvents = _lib.lookupFunction<_EngineJsonC, _EngineJsonDart>(
        'reader_engine_poll_events_json');
    _setBackgroundProcessing = _lib
        .lookupFunction<_EngineSetFlagC, _EngineSetFlagDart>(
            'reader_engine_set_background_processing');
    _setPlatformPowerState = _lib
        .lookupFunction<_EngineSetPowerStateC, _EngineSetPowerStateDart>(
            'reader_engine_set_platform_power_state');
    _powerStateJson = _lib.lookupFunction<_EngineJsonC, _EngineJsonDart>(
        'reader_engine_power_state_json');
    _libraryList = _lib.lookupFunction<_EngineJsonC, _EngineJsonDart>(
        'reader_library_list_json');
    _libraryAdd = _lib.lookupFunction<_LibraryAddC, _LibraryAddDart>(
        'reader_library_add_json');
    _libraryUpdate =
        _lib.lookupFunction<_LibraryUpdateC, _LibraryUpdateDart>(
            'reader_library_update');
    _librarySetTextSource = _lib
        .lookupFunction<_LibrarySetTextSourceC, _LibrarySetTextSourceDart>(
            'reader_library_set_text_source');
    _libraryRemove =
        _lib.lookupFunction<_LibraryRemoveC, _LibraryRemoveDart>(
            'reader_library_remove');
    _bookOpen =
        _lib.lookupFunction<_BookOpenC, _BookOpenDart>('reader_book_open');
    _bookOpenDir = _lib
        .lookupFunction<_BookOpenDirC, _BookOpenDirDart>('reader_book_open_dir');
    _bookClose =
        _lib.lookupFunction<_BookCloseC, _BookCloseDart>('reader_book_close');
    _bookId = _lib.lookupFunction<_BookIdC, _BookIdDart>('reader_book_id');
    _bookInfo = _lib
        .lookupFunction<_BookJsonC, _BookJsonDart>('reader_book_info_json');
    _bookImportFile =
        _lib.lookupFunction<_BookImportFileC, _BookImportFileDart>(
            'reader_book_import_text_file_json');
    _bookDetectLanguage =
        _lib.lookupFunction<_BookJsonC, _BookJsonDart>(
            'reader_book_detect_language_json');
    _bookSetLanguage =
        _lib.lookupFunction<_BookSetLanguageC, _BookSetLanguageDart>(
            'reader_book_set_language');
    _bookImportText =
        _lib.lookupFunction<_BookImportTextC, _BookImportTextDart>(
            'reader_book_import_text_json');
    _bookNodes =
        _lib.lookupFunction<_BookNodesC, _BookNodesDart>('reader_book_nodes_json');
    _bookNode =
        _lib.lookupFunction<_BookNodeC, _BookNodeDart>('reader_book_node_json');
    _bookSearch =
        _lib.lookupFunction<_BookSearchC, _BookSearchDart>('reader_book_search_json');
    _bookTokenAtOffset =
        _lib.lookupFunction<_BookTokenAtOffsetC, _BookTokenAtOffsetDart>(
            'reader_book_token_at_offset_json');
    _bookTextToAudio =
        _lib.lookupFunction<_BookTextToAudioC, _BookTextToAudioDart>(
            'reader_book_text_to_audio');
    _bookAudioTimeForOffset = _lib.lookupFunction<_BookAudioTimeForOffsetC,
        _BookAudioTimeForOffsetDart>('reader_book_audio_time_for_text_offset');
    _bookRequestSyncRange =
        _lib.lookupFunction<_BookRequestSyncRangeC, _BookRequestSyncRangeDart>(
            'reader_book_request_sync_range');
    _bookRequestSyncAround = _lib.lookupFunction<_BookRequestSyncAroundC,
        _BookRequestSyncAroundDart>('reader_book_request_sync_around');
    _bookRequestSyncAroundAudio = _lib.lookupFunction<
        _BookRequestSyncAroundAudioC,
        _BookRequestSyncAroundAudioDart>('reader_book_request_sync_around_audio');
    _bookRequestSyncAt =
        _lib.lookupFunction<_BookRequestSyncAtC, _BookRequestSyncAtDart>(
            'reader_book_request_sync_at');
    _bookSetFocusText =
        _lib.lookupFunction<_BookSetFocusTextC, _BookSetFocusTextDart>(
            'reader_book_set_focus_text');
    _bookSetFocusAudio =
        _lib.lookupFunction<_BookSetFocusAudioC, _BookSetFocusAudioDart>(
            'reader_book_set_focus_audio');
    _bookSyncProgress = _lib.lookupFunction<_BookJsonC, _BookJsonDart>(
        'reader_book_sync_progress_json');
    _bookCancelSync =
        _lib.lookupFunction<_BookCancelSyncC, _BookCancelSyncDart>(
            'reader_book_cancel_sync');
    _bookSyncSnapshot =
        _lib.lookupFunction<_BookSyncSnapshotC, _BookSyncSnapshotDart>(
            'reader_book_sync_snapshot_json');
    _bookSyncMap =
        _lib.lookupFunction<_BookSyncMapC, _BookSyncMapDart>(
            'reader_book_sync_map_json');
    _bookCoverage =
        _lib.lookupFunction<_BookJsonC, _BookJsonDart>('reader_book_coverage_json');
    _bookPlay =
        _lib.lookupFunction<_BookControlC, _BookControlDart>('reader_book_play');
    _bookPause =
        _lib.lookupFunction<_BookControlC, _BookControlDart>('reader_book_pause');
    _bookToggle = _lib.lookupFunction<_BookControlC, _BookControlDart>(
        'reader_book_toggle_play_pause');
    _bookStop =
        _lib.lookupFunction<_BookControlC, _BookControlDart>('reader_book_stop');
    _bookSeek =
        _lib.lookupFunction<_BookSeekC, _BookSeekDart>('reader_book_seek');
    _bookPlayback =
        _lib.lookupFunction<_BookJsonC, _BookJsonDart>('reader_book_playback_json');
    _bookSaveTextPos = _lib.lookupFunction<_BookSaveTextPosC, _BookSaveTextPosDart>(
        'reader_book_save_text_position');
    _bookLoadTextPos = _lib.lookupFunction<_BookJsonC, _BookJsonDart>(
        'reader_book_load_text_position_json');
    _bookSaveAudioPos = _lib.lookupFunction<_BookSaveAudioPosC, _BookSaveAudioPosDart>(
        'reader_book_save_audio_position');
    _bookLoadAudioPos = _lib.lookupFunction<_BookLoadAudioPosC, _BookLoadAudioPosDart>(
        'reader_book_load_audio_position');
  }

  final String libraryPath;
  final DynamicLibrary _lib;

  late final _CapiVersionDart _abiVersion;
  late final _LastErrorDart _lastError;
  late final _FreeDart _free;
  late final _EngineCreateDart _engineCreate;
  late final _EngineDestroyDart _engineDestroy;
  late final _EngineJsonDart _jobStats;
  late final _EngineJsonDart _pollEvents;
  late final _EngineSetFlagDart _setBackgroundProcessing;
  late final _EngineSetPowerStateDart _setPlatformPowerState;
  late final _EngineJsonDart _powerStateJson;
  late final _EngineJsonDart _libraryList;
  late final _LibraryAddDart _libraryAdd;
  late final _LibraryUpdateDart _libraryUpdate;
  late final _LibrarySetTextSourceDart _librarySetTextSource;
  late final _LibraryRemoveDart _libraryRemove;
  late final _BookOpenDart _bookOpen;
  late final _BookOpenDirDart _bookOpenDir;
  late final _BookCloseDart _bookClose;
  late final _BookIdDart _bookId;
  late final _BookJsonDart _bookInfo;
  late final _BookImportFileDart _bookImportFile;
  late final _BookJsonDart _bookDetectLanguage;
  late final _BookSetLanguageDart _bookSetLanguage;
  late final _BookImportTextDart _bookImportText;
  late final _BookNodesDart _bookNodes;
  late final _BookNodeDart _bookNode;
  late final _BookSearchDart _bookSearch;
  late final _BookTokenAtOffsetDart _bookTokenAtOffset;
  late final _BookTextToAudioDart _bookTextToAudio;
  late final _BookAudioTimeForOffsetDart _bookAudioTimeForOffset;
  late final _BookRequestSyncRangeDart _bookRequestSyncRange;
  late final _BookRequestSyncAroundDart _bookRequestSyncAround;
  late final _BookRequestSyncAroundAudioDart _bookRequestSyncAroundAudio;
  late final _BookRequestSyncAtDart _bookRequestSyncAt;
  late final _BookSetFocusTextDart _bookSetFocusText;
  late final _BookSetFocusAudioDart _bookSetFocusAudio;
  late final _BookJsonDart _bookSyncProgress;
  late final _BookCancelSyncDart _bookCancelSync;
  late final _BookSyncSnapshotDart _bookSyncSnapshot;
  late final _BookSyncMapDart _bookSyncMap;
  late final _BookJsonDart _bookCoverage;
  late final _BookControlDart _bookPlay;
  late final _BookControlDart _bookPause;
  late final _BookControlDart _bookToggle;
  late final _BookControlDart _bookStop;
  late final _BookSeekDart _bookSeek;
  late final _BookJsonDart _bookPlayback;
  late final _BookSaveTextPosDart _bookSaveTextPos;
  late final _BookJsonDart _bookLoadTextPos;
  late final _BookSaveAudioPosDart _bookSaveAudioPos;
  late final _BookLoadAudioPosDart _bookLoadAudioPos;

  static NativeCapi? _cached;

  /// Loads the shared library from an explicit path or the default search list.
  static NativeCapi load({String? libraryPath}) {
    final resolved = libraryPath ?? resolveLibraryPath();
    final cached = _cached;
    if (cached != null && cached.libraryPath == resolved) {
      return cached;
    }
    final capi = NativeCapi._(resolved, DynamicLibrary.open(resolved));
    if (libraryPath == null) {
      _cached = capi;
    }
    return capi;
  }

  /// Resolves `libreader_capi` for development builds and bundled desktop apps.
  static String resolveLibraryPath() {
    final env = Platform.environment['READER_CAPI_LIB'];
    if (env != null && env.isNotEmpty) {
      return env;
    }
    final extension = Platform.isMacOS
        ? 'dylib'
        : Platform.isWindows
            ? 'dll'
            : 'so';
    final fileName = 'libreader_capi.$extension';
    final sep = Platform.pathSeparator;
    final exeDir = File(Platform.resolvedExecutable).parent.path;
    final cwd = Directory.current.path;
    final candidates = <String>[
      '$exeDir${sep}lib$sep$fileName',
      '$exeDir${sep}Bundle$sep$fileName',
      '$exeDir$sep$fileName',
      '$cwd$sep..$sep' 'build${sep}tests${sep}src${sep}Capi$sep$fileName',
      '$cwd$sep..$sep' 'build${sep}debug${sep}src${sep}Capi$sep$fileName',
      '$cwd$sep..$sep' 'build${sep}release${sep}src${sep}Capi$sep$fileName',
      '$cwd${sep}build${sep}tests${sep}src${sep}Capi$sep$fileName',
    ];
    for (final candidate in candidates) {
      if (File(candidate).existsSync()) {
        return candidate;
      }
    }
    return fileName;
  }

  int get abiVersion => _abiVersion();

  String lastError() => _lastError().toDartString();

  String _take(Pointer<Utf8> ptr, String functionName) {
    if (ptr == nullptr) {
      throw NativeReaderException('$functionName: ${lastError()}');
    }
    try {
      return ptr.toDartString();
    } finally {
      _free(ptr);
    }
  }

  Pointer<ReaderEngineHandle> createEngine({
    required String libraryDbPath,
    String modelPath = '',
    String language = '',
    int workerCount = 0,
    int maxTranscribers = 1,
    double chunkSeconds = 30.0,
    bool gateBackgroundOnPower = false,
  }) {
    final db = libraryDbPath.toNativeUtf8();
    final model = modelPath.toNativeUtf8();
    final lang = language.toNativeUtf8();
    final config = calloc<ReaderEngineConfig>();
    try {
      config.ref
        ..library_db_path = db
        ..model_path = model
        ..language = lang
        ..worker_count = workerCount
        ..max_transcribers = maxTranscribers
        ..chunk_seconds = chunkSeconds
        ..gate_background_on_power = gateBackgroundOnPower ? 1 : 0;
      final engine = _engineCreate(config);
      if (engine == nullptr) {
        throw NativeReaderException('reader_engine_create: ${lastError()}');
      }
      return engine;
    } finally {
      calloc.free(config);
      malloc.free(db);
      malloc.free(model);
      malloc.free(lang);
    }
  }

  void destroyEngine(Pointer<ReaderEngineHandle> engine) => _engineDestroy(engine);

  String jobStatsJson(Pointer<ReaderEngineHandle> engine) =>
      _take(_jobStats(engine), 'reader_engine_job_stats_json');

  String pollEventsJson(Pointer<ReaderEngineHandle> engine) =>
      _take(_pollEvents(engine), 'reader_engine_poll_events_json');

  int setBackgroundProcessing(
      Pointer<ReaderEngineHandle> engine, bool enabled) {
    final result = _setBackgroundProcessing(engine, enabled ? 1 : 0);
    if (result == 0) {
      throw NativeReaderException(
          'reader_engine_set_background_processing: ${lastError()}');
    }
    return result;
  }

  /// powerSource: 0 = unknown, 1 = battery, 2 = charging.
  int setPlatformPowerState(Pointer<ReaderEngineHandle> engine, int powerSource,
      {required bool idle, required bool lowPowerMode}) {
    final result = _setPlatformPowerState(
        engine, powerSource, idle ? 1 : 0, lowPowerMode ? 1 : 0);
    if (result == 0) {
      throw NativeReaderException(
          'reader_engine_set_platform_power_state: ${lastError()}');
    }
    return result;
  }

  String powerStateJson(Pointer<ReaderEngineHandle> engine) =>
      _take(_powerStateJson(engine), 'reader_engine_power_state_json');

  String libraryListJson(Pointer<ReaderEngineHandle> engine) =>
      _take(_libraryList(engine), 'reader_library_list_json');

  String libraryAddJson(Pointer<ReaderEngineHandle> engine, String bookDir,
      String title, String author) {
    final dir = bookDir.toNativeUtf8();
    final t = title.toNativeUtf8();
    final a = author.toNativeUtf8();
    try {
      return _take(_libraryAdd(engine, dir, t, a), 'reader_library_add_json');
    } finally {
      malloc.free(dir);
      malloc.free(t);
      malloc.free(a);
    }
  }

  int libraryUpdate(Pointer<ReaderEngineHandle> engine, int bookId, String title,
      String author) {
    final t = title.toNativeUtf8();
    final a = author.toNativeUtf8();
    try {
      return _libraryUpdate(engine, bookId, t, a);
    } finally {
      malloc.free(t);
      malloc.free(a);
    }
  }

  int librarySetTextSource(Pointer<ReaderEngineHandle> engine, int bookId,
      String textPath, String format) {
    final p = textPath.toNativeUtf8();
    final f = format.toNativeUtf8();
    try {
      return _librarySetTextSource(engine, bookId, p, f);
    } finally {
      malloc.free(p);
      malloc.free(f);
    }
  }

  int libraryRemove(Pointer<ReaderEngineHandle> engine, int bookId) =>
      _libraryRemove(engine, bookId);

  Pointer<ReaderBookHandle> bookOpen(
      Pointer<ReaderEngineHandle> engine, int bookId) {
    final book = _bookOpen(engine, bookId);
    if (book == nullptr) {
      throw NativeReaderException('reader_book_open: ${lastError()}');
    }
    return book;
  }

  Pointer<ReaderBookHandle> bookOpenDir(Pointer<ReaderEngineHandle> engine,
      String bookDir, String title, String author) {
    final dir = bookDir.toNativeUtf8();
    final t = title.toNativeUtf8();
    final a = author.toNativeUtf8();
    try {
      final book = _bookOpenDir(engine, dir, t, a);
      if (book == nullptr) {
        throw NativeReaderException('reader_book_open_dir: ${lastError()}');
      }
      return book;
    } finally {
      malloc.free(dir);
      malloc.free(t);
      malloc.free(a);
    }
  }

  void bookClose(Pointer<ReaderBookHandle> book) => _bookClose(book);

  int bookId(Pointer<ReaderBookHandle> book) => _bookId(book);

  String bookInfoJson(Pointer<ReaderBookHandle> book) =>
      _take(_bookInfo(book), 'reader_book_info_json');

  String detectLanguageJson(Pointer<ReaderBookHandle> book) =>
      _take(_bookDetectLanguage(book), 'reader_book_detect_language_json');

  int setLanguage(Pointer<ReaderBookHandle> book, String language) {
    final lang = language.toNativeUtf8();
    try {
      return _bookSetLanguage(book, lang);
    } finally {
      malloc.free(lang);
    }
  }

  String importTextFileJson(Pointer<ReaderBookHandle> book, String path,
      String format) {
    final p = path.toNativeUtf8();
    final f = format.toNativeUtf8();
    try {
      return _take(_bookImportFile(book, p, f),
          'reader_book_import_text_file_json');
    } finally {
      malloc.free(p);
      malloc.free(f);
    }
  }

  String importTextJson(Pointer<ReaderBookHandle> book, String text,
      String format, String sourceName) {
    final t = text.toNativeUtf8();
    final f = format.toNativeUtf8();
    final s = sourceName.toNativeUtf8();
    try {
      return _take(_bookImportText(book, t, f, s),
          'reader_book_import_text_json');
    } finally {
      malloc.free(t);
      malloc.free(f);
      malloc.free(s);
    }
  }

  String nodesJson(
          Pointer<ReaderBookHandle> book, int kind, int offset, int limit) =>
      _take(_bookNodes(book, kind, offset, limit), 'reader_book_nodes_json');

  String nodeJson(Pointer<ReaderBookHandle> book, int nodeId) =>
      _take(_bookNode(book, nodeId), 'reader_book_node_json');

  String searchJson(
      Pointer<ReaderBookHandle> book,
      String query,
      int limit,
      int offset,
      int prefixLast,
      int sortRelevance,
      int snippetRadius) {
    final q = query.toNativeUtf8();
    try {
      return _take(
          _bookSearch(
              book, q, limit, offset, prefixLast, sortRelevance, snippetRadius),
          'reader_book_search_json');
    } finally {
      malloc.free(q);
    }
  }

  String tokenAtOffsetJson(Pointer<ReaderBookHandle> book, int displayOffset) =>
      _take(_bookTokenAtOffset(book, displayOffset),
          'reader_book_token_at_offset_json');

  double textToAudio(Pointer<ReaderBookHandle> book, int nodeId, int tokenIndex,
          int globalTokenIndex, int charOffset, bool includeTentative) =>
      _bookTextToAudio(book, nodeId, tokenIndex, globalTokenIndex, charOffset,
          includeTentative ? 1 : 0);

  double audioTimeForTextOffset(
          Pointer<ReaderBookHandle> book, int displayOffset, bool includeTentative) =>
      _bookAudioTimeForOffset(book, displayOffset, includeTentative ? 1 : 0);

  int requestSyncRange(Pointer<ReaderBookHandle> book, double start,
          double end, int priority) =>
      _bookRequestSyncRange(book, start, end, priority);

  int requestSyncAround(Pointer<ReaderBookHandle> book, double center,
          int chunksBehind, int chunksAhead, int priority) =>
      _bookRequestSyncAround(book, center, chunksBehind, chunksAhead, priority);

  int requestSyncAroundAudio(Pointer<ReaderBookHandle> book, double seconds) =>
      _bookRequestSyncAroundAudio(book, seconds);

  int requestSyncAt(Pointer<ReaderBookHandle> book, int nodeId, int tokenIndex,
          int globalTokenIndex, int charOffset) =>
      _bookRequestSyncAt(
          book, nodeId, tokenIndex, globalTokenIndex, charOffset);

  int setFocusText(Pointer<ReaderBookHandle> book, int nodeId, int tokenIndex,
          int globalTokenIndex, int charOffset) =>
      _bookSetFocusText(book, nodeId, tokenIndex, globalTokenIndex, charOffset);

  int setFocusAudio(Pointer<ReaderBookHandle> book, double seconds, int playing,
          double playbackRate) =>
      _bookSetFocusAudio(book, seconds, playing, playbackRate);

  String syncProgressJson(Pointer<ReaderBookHandle> book) =>
      _take(_bookSyncProgress(book), 'reader_book_sync_progress_json');

  int cancelSync(Pointer<ReaderBookHandle> book) => _bookCancelSync(book);

  String syncSnapshotJson(
          Pointer<ReaderBookHandle> book, double audioSeconds, bool includeTentative) =>
      _take(_bookSyncSnapshot(book, audioSeconds, includeTentative ? 1 : 0),
          'reader_book_sync_snapshot_json');

  String syncMapJson(Pointer<ReaderBookHandle> book, bool includeTentative) =>
      _take(_bookSyncMap(book, includeTentative ? 1 : 0),
          'reader_book_sync_map_json');

  String coverageJson(Pointer<ReaderBookHandle> book) =>
      _take(_bookCoverage(book), 'reader_book_coverage_json');

  int play(Pointer<ReaderBookHandle> book) => _bookPlay(book);
  int pause(Pointer<ReaderBookHandle> book) => _bookPause(book);
  int togglePlayPause(Pointer<ReaderBookHandle> book) => _bookToggle(book);
  int stop(Pointer<ReaderBookHandle> book) => _bookStop(book);
  int seek(Pointer<ReaderBookHandle> book, double seconds) =>
      _bookSeek(book, seconds);

  String playbackJson(Pointer<ReaderBookHandle> book) =>
      _take(_bookPlayback(book), 'reader_book_playback_json');

  int saveTextPosition(Pointer<ReaderBookHandle> book, int nodeId,
          int tokenIndex, int globalTokenIndex, int charOffset) =>
      _bookSaveTextPos(book, nodeId, tokenIndex, globalTokenIndex, charOffset);

  String loadTextPositionJson(Pointer<ReaderBookHandle> book) =>
      _take(_bookLoadTextPos(book), 'reader_book_load_text_position_json');

  int saveAudioPosition(Pointer<ReaderBookHandle> book, double seconds) =>
      _bookSaveAudioPos(book, seconds);

  double loadAudioPosition(Pointer<ReaderBookHandle> book) =>
      _bookLoadAudioPos(book);
}
