import 'dart:io';
import 'dart:math' as math;
import 'dart:typed_data';

import 'package:flutter_test/flutter_test.dart';
import 'package:reader_ui/backend.dart';
import 'package:reader_ui/models.dart';
import 'package:reader_ui/native/capi_bindings.dart';
import 'package:reader_ui/native/native_backend.dart';

/// Writes a small mono 16-bit PCM WAV file so the core can scan an audiobook.
void _writeWav(String path, {double seconds = 1.0, int sampleRate = 16000}) {
  final sampleCount = (seconds * sampleRate).round();
  final dataBytes = sampleCount * 2;
  final bytes = BytesBuilder();
  void writeAscii(String value) => bytes.add(value.codeUnits);
  void writeUint32(int value) {
    final data = ByteData(4)..setUint32(0, value, Endian.little);
    bytes.add(data.buffer.asUint8List());
  }

  void writeUint16(int value) {
    final data = ByteData(2)..setUint16(0, value, Endian.little);
    bytes.add(data.buffer.asUint8List());
  }

  writeAscii('RIFF');
  writeUint32(36 + dataBytes);
  writeAscii('WAVE');
  writeAscii('fmt ');
  writeUint32(16);
  writeUint16(1);
  writeUint16(1);
  writeUint32(sampleRate);
  writeUint32(sampleRate * 2);
  writeUint16(2);
  writeUint16(16);
  writeAscii('data');
  writeUint32(dataBytes);
  for (var i = 0; i < sampleCount; i++) {
    final sample =
        (math.sin(2 * math.pi * 440 * i / sampleRate) * 8000).round();
    writeUint16(sample & 0xffff);
  }
  File(path).writeAsBytesSync(bytes.takeBytes());
}

void main() {
  final libraryPath = NativeCapi.resolveLibraryPath();
  final hasNativeLibrary = File(libraryPath).existsSync();

  test(
    'native backend drives the C++ core through FFI',
    () async {
      final tempDir = Directory.systemTemp.createTempSync('reader_ffi_test_');
      addTearDown(() {
        if (tempDir.existsSync()) {
          tempDir.deleteSync(recursive: true);
        }
      });

      final bookDir = Directory('${tempDir.path}/book')..createSync();
      _writeWav('${bookDir.path}/audio.wav');
      File('${bookDir.path}/story.txt')
          .writeAsStringSync('Alpha bravo charlie. Delta echo foxtrot.');

      final backend = NativeBackend(
        libraryDbPath: '${tempDir.path}/library.db',
        libraryPath: libraryPath,
        workerCount: 1,
        maxTranscribers: 1,
      );
      addTearDown(backend.dispose);

      final added = await backend.addBook(
        bookDir.path,
        title: 'FFI Book',
        author: 'Dart Bridge',
      );
      expect(added.id, greaterThan(0));
      expect((await backend.listBooks()).single.title, 'FFI Book');

      final book = await backend.openBook(added.id);
      expect((await book.info()).hasAudio, isTrue);

      await book.importTextFile('story.txt', format: 'txt');

      final info = await book.info();
      expect(info.hasText, isTrue);
      final blocks = await book.blocks();
      expect(
        blocks.map((block) => block.text).join('\n'),
        contains('Alpha bravo charlie.'),
      );

      final response = await book.search('echo');
      expect(response.totalMatches, 1);
      expect(response.hits.single.snippet, contains('foxtrot'));

      await book.saveTextPosition(const TextPosition(
        nodeId: 1,
        tokenIndex: -1,
        globalTokenIndex: -1,
        charOffset: 5,
      ));
      expect((await book.info()).textPosition, isNotNull);

      final progress = await book.syncProgress();
      expect(progress.totalSeconds, greaterThan(0));
      expect(progress.state, isNot('unavailable'));
      expect(
        await book.setFocusText(const TextPosition(
          nodeId: 1,
          tokenIndex: -1,
          globalTokenIndex: -1,
          charOffset: 5,
        )),
        1,
      );
      expect(await book.setFocusAudio(0.5, playing: true), 1);
      await expectLater(
        book.requestSyncAroundAudio(0.5),
        throwsA(isA<ReaderBackendException>()),
      );
      await backend.setBackgroundProcessing(false);
      await backend.setBackgroundProcessing(true);

      await book.play();
      await Future<void>.delayed(const Duration(milliseconds: 250));
      final playing = await book.playback();
      expect(playing.isPlaying, isTrue);
      expect(playing.position, greaterThan(0));

      await book.pause();
      expect((await book.playback()).state, 'paused');
      await book.seek(0.5);
      expect((await book.playback()).position, closeTo(0.5, 0.05));
      await book.stop();

      await book.saveAudioPosition(0.25);
      expect(await book.loadAudioPosition(), 0.25);

      final events = await backend.pollEvents();
      expect(events.any((event) => event['type'] == 'text_imported'), isTrue);
      expect(events.any((event) => event['type'] == 'sync_progress'), isTrue);

      await book.close();
    },
    skip: hasNativeLibrary
        ? false
        : 'libreader_capi not built at $libraryPath (run just test or '
            'cmake --build --preset tests first)',
  );

  test(
    'native backend adds a text-only book from a file',
    () async {
      final tempDir = Directory.systemTemp.createTempSync('reader_ffi_text_');
      addTearDown(() {
        if (tempDir.existsSync()) {
          tempDir.deleteSync(recursive: true);
        }
      });
      final textFile = File('${tempDir.path}/My Story.txt')
        ..writeAsStringSync('Alpha bravo charlie. Delta echo foxtrot.');
      final canonical = textFile.resolveSymbolicLinksSync();

      final backend = NativeBackend(
        libraryDbPath: '${tempDir.path}/library.db',
        libraryPath: libraryPath,
        workerCount: 1,
        maxTranscribers: 1,
      );
      addTearDown(backend.dispose);

      final added = await backend.addTextBook(textFile.path);
      expect(added.id, greaterThan(0));
      expect(added.title, 'My Story');
      expect(added.textPath, canonical);
      expect(added.bookDir, isNot(tempDir.path));

      final listed = await backend.listBooks();
      expect(listed.single.id, added.id);
      expect(listed.single.textPath, canonical);

      final book = await backend.openBook(added.id);
      final info = await book.info();
      expect(info.hasText, isTrue);
      expect(info.hasAudio, isFalse);
      final blocks = await book.blocks();
      expect(
        blocks.map((block) => block.text).join('\n'),
        contains('Alpha bravo charlie.'),
      );
      await book.close();
    },
    skip: hasNativeLibrary
        ? false
        : 'libreader_capi not built at $libraryPath (run just test or '
            'cmake --build --preset tests first)',
  );
}
