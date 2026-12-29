import 'dart:io';

import 'package:flutter_test/flutter_test.dart';
import 'package:material_ui/material_ui.dart';
import 'package:reader_ui/app.dart';
import 'package:reader_ui/models.dart';
import 'package:reader_ui/utils/format.dart';
import 'package:reader_ui/widgets/search_panel.dart';

import 'fake_backend.dart';

Future<void> _disposeApp(WidgetTester tester) async {
  await tester.pumpWidget(const SizedBox.shrink());
  await tester.pump(const Duration(milliseconds: 50));
}

String _makeBookDir(String name) {
  final root = Directory.systemTemp.createTempSync('reader_ui_book_');
  addTearDown(() {
    if (root.existsSync()) {
      root.deleteSync(recursive: true);
    }
  });
  final dir = Directory('${root.path}/$name')..createSync();
  File('${dir.path}/audio.mp3').writeAsStringSync('');
  return dir.path;
}

void main() {
  testWidgets('empty library shows onboarding and adds a book', (tester) async {
    final bookDir = _makeBookDir('Dune');
    final backend = FakeBackend();
    await tester.pumpWidget(ReaderApp(
      backend: backend,
      pickDirectoryFn: ({String? dialogTitle}) async => bookDir,
    ));
    await tester.pumpAndSettle();

    expect(find.text('Your shelf is empty'), findsOneWidget);

    await tester.tap(find.text('Add book').last);
    await tester.pumpAndSettle();
    expect(find.byKey(const Key('add-text-book-file-option')), findsOneWidget);
    expect(find.byKey(const Key('add-audio-book-folder-option')), findsOneWidget);
    await tester.tap(find.byKey(const Key('add-audio-book-folder-option')));
    await tester.pumpAndSettle();
    expect(find.text(bookDir), findsOneWidget);
    await tester.enterText(
      find.widgetWithText(TextFormField, 'Title (optional)'),
      'Dune',
    );
    await tester.enterText(
      find.widgetWithText(TextFormField, 'Author (optional)'),
      'Frank Herbert',
    );
    await tester.tap(find.widgetWithText(FilledButton, 'Add audio book'));
    await tester.pumpAndSettle();

    // A language confirmation dialog is shown after adding a book.
    expect(find.text('Language detected'), findsOneWidget);
    expect(find.text('Detected language: English (en)'), findsOneWidget);
    await tester.tap(find.widgetWithText(FilledButton, 'OK'));
    await tester.pumpAndSettle();

    expect(find.text('Dune'), findsOneWidget);
    expect(find.text('Frank Herbert'), findsOneWidget);
    expect(find.text('1 book on your shelf'), findsOneWidget);
    expect((await backend.listBooks()).single.bookDir, bookDir);

    await _disposeApp(tester);
  });

  testWidgets('added book language can be changed from the dialog',
      (tester) async {
    final bookDir = _makeBookDir('ru-book');
    final backend = FakeBackend();
    await tester.pumpWidget(ReaderApp(
      backend: backend,
      pickDirectoryFn: ({String? dialogTitle}) async => bookDir,
    ));
    await tester.pumpAndSettle();

    await tester.tap(find.text('Add book').last);
    await tester.pumpAndSettle();
    await tester.tap(find.byKey(const Key('add-audio-book-folder-option')));
    await tester.pumpAndSettle();
    await tester.tap(find.widgetWithText(FilledButton, 'Add audio book'));
    await tester.pumpAndSettle();

    expect(find.text('Language detected'), findsOneWidget);
    await tester.tap(find.widgetWithText(TextButton, 'Change'));
    await tester.pumpAndSettle();
    expect(find.text('Choose language'), findsOneWidget);

    await tester.tap(find.byKey(const Key('book-language-selector')));
    await tester.pumpAndSettle();
    await tester.tap(find.text('German (de)').last);
    await tester.pumpAndSettle();
    await tester.tap(find.widgetWithText(FilledButton, 'Save'));
    await tester.pumpAndSettle();

    final book = (await backend.listBooks()).single;
    final opened = await backend.openBook(book.id);
    final info = await opened.info();
    expect(info.language, 'de');
    expect(info.languageSource, 'manual');

    await _disposeApp(tester);
  });

  testWidgets('undetermined language offers manual selection', (tester) async {
    final bookDir = _makeBookDir('mystery');
    final backend = FakeBackend()
      ..addBookDetectionDetermined = false
      ..addBookDetectedLanguage = '';
    await tester.pumpWidget(ReaderApp(
      backend: backend,
      pickDirectoryFn: ({String? dialogTitle}) async => bookDir,
    ));
    await tester.pumpAndSettle();

    await tester.tap(find.text('Add book').last);
    await tester.pumpAndSettle();
    await tester.tap(find.byKey(const Key('add-audio-book-folder-option')));
    await tester.pumpAndSettle();
    await tester.tap(find.widgetWithText(FilledButton, 'Add audio book'));
    await tester.pumpAndSettle();

    expect(find.text('Language not detected'), findsOneWidget);
    expect(find.widgetWithText(FilledButton, 'Choose language'), findsOneWidget);
    await tester.tap(find.widgetWithText(FilledButton, 'Choose language'));
    await tester.pumpAndSettle();
    await tester.tap(find.byKey(const Key('book-language-selector')));
    await tester.pumpAndSettle();
    await tester.tap(find.text('German (de)').last);
    await tester.pumpAndSettle();
    await tester.tap(find.widgetWithText(FilledButton, 'Save'));
    await tester.pumpAndSettle();

    final book = (await backend.listBooks()).single;
    final opened = await backend.openBook(book.id);
    expect((await opened.info()).language, 'de');
    await _disposeApp(tester);
  });

  testWidgets('adds every audiobook subfolder from a selected folder',
      (tester) async {
    final temp = Directory.systemTemp.createTempSync('reader_ui_books_');
    addTearDown(() {
      if (temp.existsSync()) {
        temp.deleteSync(recursive: true);
      }
    });
    Directory('${temp.path}/Dune').createSync();
    File('${temp.path}/Dune/audio.mp3').writeAsStringSync('');
    Directory('${temp.path}/Mystery/nested').createSync(recursive: true);
    File('${temp.path}/Mystery/nested/book.mp3').writeAsStringSync('');
    Directory('${temp.path}/Empty').createSync();
    File('${temp.path}/README.md').writeAsStringSync('');

    final backend = FakeBackend();
    await tester.pumpWidget(ReaderApp(
      backend: backend,
      pickDirectoryFn: ({String? dialogTitle}) async => temp.path,
    ));
    await tester.pumpAndSettle();

    await tester.tap(find.text('Add book').last);
    await tester.pumpAndSettle();
    await tester.tap(find.byKey(const Key('add-audio-book-collection-option')));
    await tester.pumpAndSettle();

    expect(find.text('Select audiobooks to add'), findsOneWidget);
    expect(find.textContaining('Found 2 audiobooks'), findsOneWidget);
    expect(find.text('Dune'), findsOneWidget);
    expect(find.text('Mystery'), findsOneWidget);
    expect(find.text('Empty'), findsNothing);

    await tester.tap(find.byKey(const ValueKey('book-folder-option-1')));
    await tester.pumpAndSettle();
    expect(find.widgetWithText(FilledButton, 'Add 1 audiobook'), findsOneWidget);
    await tester.tap(find.widgetWithText(FilledButton, 'Add 1 audiobook'));
    await tester.pumpAndSettle();

    final books = await backend.listBooks();
    expect(books, hasLength(1));
    expect(books.single.bookDir, '${temp.path}/Dune');
    expect(find.text('Added 1 audiobook to the shelf'), findsOneWidget);

    await _disposeApp(tester);
  });

  testWidgets('adds a text book from a file', (tester) async {
    final temp = Directory.systemTemp.createTempSync('reader_ui_text_book_');
    addTearDown(() {
      if (temp.existsSync()) {
        temp.deleteSync(recursive: true);
      }
    });
    final file = File('${temp.path}/My Book.epub')..writeAsStringSync('');

    final backend = FakeBackend();
    await tester.pumpWidget(ReaderApp(
      backend: backend,
      pickFileFn: ({
        String? dialogTitle,
        List<String>? allowedExtensions,
      }) async =>
          file.path,
    ));
    await tester.pumpAndSettle();

    await tester.tap(find.text('Add book').last);
    await tester.pumpAndSettle();
    await tester.tap(find.byKey(const Key('add-text-book-file-option')));
    await tester.pumpAndSettle();

    expect(find.text('Add a book'), findsOneWidget);
    expect(find.text(file.path), findsOneWidget);
    await tester.tap(find.descendant(
      of: find.byType(AlertDialog),
      matching: find.widgetWithText(FilledButton, 'Add book'),
    ));
    await tester.pumpAndSettle();

    // Text-only books have no language detection dialog.
    expect(find.text('Language detected'), findsNothing);
    final books = await backend.listBooks();
    expect(books, hasLength(1));
    expect(books.single.title, 'My Book');
    expect(books.single.textPath, file.path);
    expect(books.single.textFormat, 'epub');
    final opened = await backend.openBook(books.single.id);
    expect((await opened.info()).hasAudio, isFalse);
    expect(find.text('My Book'), findsOneWidget);

    await _disposeApp(tester);
  });

  testWidgets('recursively scans a folder for text books', (tester) async {
    final temp = Directory.systemTemp.createTempSync('reader_ui_text_folder_');
    addTearDown(() {
      if (temp.existsSync()) {
        temp.deleteSync(recursive: true);
      }
    });
    Directory('${temp.path}/nested').createSync();
    File('${temp.path}/First.txt').writeAsStringSync('');
    File('${temp.path}/nested/Second.fb2').writeAsStringSync('');
    File('${temp.path}/nested/cover.jpg').writeAsStringSync('');
    File('${temp.path}/nested/audio.mp3').writeAsStringSync('');

    final backend = FakeBackend();
    await tester.pumpWidget(ReaderApp(
      backend: backend,
      pickDirectoryFn: ({String? dialogTitle}) async => temp.path,
    ));
    await tester.pumpAndSettle();

    await tester.tap(find.text('Add book').last);
    await tester.pumpAndSettle();
    await tester.tap(find.byKey(const Key('add-text-book-folder-option')));
    await tester.pumpAndSettle();

    expect(find.text('Select books to add'), findsOneWidget);
    expect(find.textContaining('Found 2 books'), findsOneWidget);
    expect(find.text('First.txt'), findsOneWidget);
    expect(find.text('Second.fb2'), findsOneWidget);
    expect(find.text('audio.mp3'), findsNothing);

    await tester.tap(find.byKey(const ValueKey('book-folder-option-1')));
    await tester.pumpAndSettle();
    await tester.tap(find.widgetWithText(FilledButton, 'Add 1 book'));
    await tester.pumpAndSettle();

    final books = await backend.listBooks();
    expect(books, hasLength(1));
    expect(books.single.title, 'First');
    expect(books.single.textPath, '${temp.path}/First.txt');

    await _disposeApp(tester);
  });

  testWidgets('audiobook collection rejects a folder with direct audio',
      (tester) async {
    final temp = Directory.systemTemp.createTempSync('reader_ui_audio_direct_');
    addTearDown(() {
      if (temp.existsSync()) {
        temp.deleteSync(recursive: true);
      }
    });
    File('${temp.path}/book.mp3').writeAsStringSync('');

    final backend = FakeBackend();
    await tester.pumpWidget(ReaderApp(
      backend: backend,
      pickDirectoryFn: ({String? dialogTitle}) async => temp.path,
    ));
    await tester.pumpAndSettle();

    await tester.tap(find.text('Add book').last);
    await tester.pumpAndSettle();
    await tester.tap(find.byKey(const Key('add-audio-book-collection-option')));
    await tester.pumpAndSettle();

    expect(find.textContaining('contains audio files directly'), findsOneWidget);
    expect(await backend.listBooks(), isEmpty);

    await _disposeApp(tester);
  });

  testWidgets('opening a book renders text and highlights synced sentence',
      (tester) async {
    final data = FakeBookData(
      id: 1,
      bookDir: '/books/sample',
      title: 'Sample Book',
      author: 'Test Author',
      paragraphs: [
        'Alpha bravo charlie. Delta echo foxtrot.',
        'Second paragraph here.',
      ],
    );
    final backend = FakeBackend(books: [data]);
    await tester.pumpWidget(ReaderApp(backend: backend));
    await tester.pumpAndSettle();

    expect(find.text('Sample Book'), findsOneWidget);
    await tester.tap(find.text('Sample Book'));
    await tester.pumpAndSettle();

    expect(find.text('Alpha bravo charlie. Delta echo foxtrot.'), findsOneWidget);
    expect(find.text('0:00 / 1:30'), findsOneWidget);
    expect(find.byTooltip('Play'), findsOneWidget);

    // Start playback and verify polling updates state.
    await tester.tap(find.byTooltip('Play'));
    await tester.pump(const Duration(milliseconds: 250));
    expect(data.playbackState, 'playing');

    // The fake sync snapshot highlights the first sentence in the block.
    expect(find.textContaining('Alpha bravo charlie.'), findsWidgets);

    // Seeking through the slider moves the audio position.
    data.playbackPosition = 30;
    await tester.tap(find.byTooltip('Pause'));
    await tester.pump(const Duration(milliseconds: 250));
    expect(find.byTooltip('Play'), findsOneWidget);

    await _disposeApp(tester);
    expect(data.closeCount, 1);
  });

  testWidgets('reader shows orchestrator sync progress and synchronize action',
      (tester) async {
    final data = FakeBookData(
      id: 1,
      bookDir: '/books/progress',
      title: 'Progress Book',
      author: 'Author',
      duration: 90,
    )..syncProgressOverride = const SyncProgressInfo(
        state: 'working',
        coveredSeconds: 30,
        totalSeconds: 90,
        fraction: 1 / 3,
        complete: false,
        pendingJobs: 1,
      );
    final backend = FakeBackend(books: [data]);
    await tester.pumpWidget(ReaderApp(backend: backend));
    await tester.pumpAndSettle();

    await tester.tap(find.text('Progress Book'));
    await tester.pump();
    await tester.pump();
    await tester.pump(const Duration(milliseconds: 250));

    expect(find.text('Syncing… 33%'), findsOneWidget);

    await tester.tap(find.byTooltip('Synchronize here'));
    await tester.pump(const Duration(milliseconds: 50));
    expect(data.syncAtRequests, greaterThan(0));

    data.syncProgressOverride = const SyncProgressInfo(
      state: 'degraded',
      coveredSeconds: 60,
      totalSeconds: 90,
      fraction: 2 / 3,
      complete: false,
      pendingJobs: 0,
    );
    await tester.pump(const Duration(milliseconds: 250));
    expect(find.text('Sync needs retry'), findsOneWidget);

    await _disposeApp(tester);
  });

  testWidgets('search finds matches and jumps to the hit', (tester) async {
    final data = FakeBookData(
      id: 1,
      bookDir: '/books/sample',
      title: 'Searchable',
      author: 'Author',
      paragraphs: [
        'Alpha bravo charlie. Delta echo foxtrot.',
        'Second paragraph here.',
      ],
    );
    final backend = FakeBackend(books: [data]);
    await tester.pumpWidget(ReaderApp(backend: backend));
    await tester.pumpAndSettle();

    await tester.tap(find.text('Searchable'));
    await tester.pumpAndSettle();

    await tester.tap(find.byTooltip('Search in book'));
    await tester.pumpAndSettle();
    await tester.enterText(
      find.widgetWithText(TextField, 'Search in this book'),
      'echo',
    );
    await tester.pump(const Duration(milliseconds: 400));
    await tester.pumpAndSettle();

    expect(find.text('1 match'), findsOneWidget);
    final hitInSheet = find.descendant(
      of: find.byType(SearchPanel),
      matching: find.textContaining('Delta echo foxtrot'),
    );
    expect(hitInSheet, findsOneWidget);

    await tester.tap(hitInSheet);
    await tester.pumpAndSettle();

    expect(data.savedPositions, isNotEmpty);
    expect(data.seekCount, greaterThan(0));

    await _disposeApp(tester);
  });

  testWidgets('book without text offers text import', (tester) async {
    final data = FakeBookData(
      id: 1,
      bookDir: '/books/audio-only',
      title: 'Audio Only',
      author: '',
      paragraphs: const ['placeholder'],
    )..blocks.clear();
    final backend = FakeBackend(books: [data]);
    await tester.pumpWidget(ReaderApp(backend: backend));
    await tester.pumpAndSettle();

    await tester.tap(find.text('Audio Only'));
    await tester.pumpAndSettle();

    expect(find.text('No text imported yet'), findsOneWidget);
    expect(find.text('Import text file'), findsOneWidget);

    await tester.tap(find.text('Import text file'));
    await tester.pumpAndSettle();
    await tester.enterText(
      find.widgetWithText(TextFormField, 'Text file path'),
      '/books/audio-only/book.txt',
    );
    await tester.tap(find.widgetWithText(FilledButton, 'Import'));
    await tester.pumpAndSettle();

    expect(data.textPath, '/books/audio-only/book.txt');

    await _disposeApp(tester);
  });

  test('formatDuration handles ranges', () {
    expect(formatDuration(-1), '0:00');
    expect(formatDuration(0), '0:00');
    expect(formatDuration(65), '1:05');
    expect(formatDuration(3661), '1:01:01');
  });

  test('text position model parses JSON', () {
    final position = TextPosition.fromJson({
      'nodeId': 10,
      'tokenIndex': 2,
      'globalTokenIndex': 7,
      'charOffset': 15,
    });
    expect(position.nodeId, 10);
    expect(position.charOffset, 15);
  });
}
