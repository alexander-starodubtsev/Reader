import 'dart:io';

import 'package:flutter_test/flutter_test.dart';
import 'package:reader_ui/book_scanner.dart';

void main() {
  group('book scanner', () {
    late Directory temp;

    setUp(() async {
      temp = await Directory.systemTemp.createTemp('reader_scanner_test_');
    });

    tearDown(() async {
      if (temp.existsSync()) {
        await temp.delete(recursive: true);
      }
    });

    test('recognizes supported audio and text extensions', () {
      expect(isSupportedAudioFile('/books/a/chapter.MP3'), isTrue);
      expect(isSupportedTextFile('/books/a/book.fb2'), isTrue);
      expect(isSupportedBookFile('/books/a/book.txt'), isTrue);
      expect(isSupportedBookFile('/books/a/cover.jpg'), isFalse);
      expect(isSupportedBookFile('/books/a/noextension'), isFalse);
    });

    test('hasAudioFiles scans chapter folders and ignores hidden ones', () async {
      final book = Directory('${temp.path}/My Book');
      await Directory('${book.path}/Chapters').create(recursive: true);
      expect(hasAudioFiles(book.path), isFalse);

      await File('${book.path}/Chapters/part1.flac').writeAsString('');
      expect(hasAudioFiles(book.path), isTrue);
      expect(hasDirectAudioFiles(book.path), isFalse);
      expect(hasDirectAudioFiles('${book.path}/Chapters'), isTrue);

      final hidden = Directory('${temp.path}/Hidden');
      await Directory('${hidden.path}/.cache').create(recursive: true);
      await File('${hidden.path}/.cache/book.mp3').writeAsString('');
      expect(hasAudioFiles(hidden.path), isFalse);
    });

    test('findTextBooks finds files recursively and ignores audio', () async {
      await Directory('${temp.path}/nested/deeper').create(recursive: true);
      final first = '${temp.path}/First.txt';
      final second = '${temp.path}/nested/deeper/Second.fb2';
      await File(first).writeAsString('');
      await File(second).writeAsString('');
      await File('${temp.path}/nested/cover.jpg').writeAsString('');
      await File('${temp.path}/nested/audio.mp3').writeAsString('');
      await Directory('${temp.path}/.hidden').create();
      await File('${temp.path}/.hidden/hidden.epub').writeAsString('');

      expect(findTextBooks(temp.path), [first, second]);
      expect(findTextBooks(second), [second]);
      expect(findTextBooks('${temp.path}/nested/audio.mp3'), isEmpty);
    });

    test('findAudioBooksInFolder uses strict immediate subfolders', () async {
      await Directory('${temp.path}/Zeta').create();
      await File('${temp.path}/Zeta/book.mp3').writeAsString('');
      await Directory('${temp.path}/Alpha/discs').create(recursive: true);
      await File('${temp.path}/Alpha/discs/part1.wav').writeAsString('');
      await Directory('${temp.path}/TextOnly').create();
      await File('${temp.path}/TextOnly/book.txt').writeAsString('');
      await Directory('${temp.path}/Empty').create();
      await Directory('${temp.path}/.hidden').create();
      await File('${temp.path}/.hidden/book.mp3').writeAsString('');

      final folders = findAudioBooksInFolder(temp.path);
      expect(folders, [
        '${temp.path}/Alpha',
        '${temp.path}/Zeta',
      ]);
    });

    test('findAudioBooksInFolder handles missing folder', () {
      expect(findAudioBooksInFolder('${temp.path}/missing'), isEmpty);
    });
  });
}
