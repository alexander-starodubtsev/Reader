import 'package:material_ui/material_ui.dart';

import '../backend.dart';
import '../book_scanner.dart';
import '../directory_picker.dart';
import '../languages.dart';
import '../models.dart';
import 'reader_screen.dart';

/// Library shelf listing all registered books and allowing add/edit/remove.
class LibraryScreen extends StatefulWidget {
  const LibraryScreen({
    super.key,
    required this.backend,
    this.pickDirectoryFn = pickDirectory,
    this.pickFileFn = pickBookFile,
  });

  final ReaderBackend backend;
  final DirectoryPicker pickDirectoryFn;
  final BookFilePicker pickFileFn;

  @override
  State<LibraryScreen> createState() => _LibraryScreenState();
}

class _LibraryScreenState extends State<LibraryScreen> {
  List<LibraryBook> _books = const [];
  bool _loading = true;
  bool _adding = false;
  String? _error;

  @override
  void initState() {
    super.initState();
    _load();
  }

  Future<void> _load() async {
    setState(() {
      _loading = true;
      _error = null;
    });
    try {
      final books = await widget.backend.listBooks();
      if (!mounted) {
        return;
      }
      setState(() {
        _books = books;
        _loading = false;
      });
    } catch (error) {
      if (!mounted) {
        return;
      }
      setState(() {
        _error = error.toString();
        _loading = false;
      });
    }
  }

  void _showMessage(String message) {
    if (!mounted) {
      return;
    }
    ScaffoldMessenger.of(context)
        .showSnackBar(SnackBar(content: Text(message)));
  }

  Future<void> _openBook(LibraryBook book) async {
    await Navigator.of(context).push(
      MaterialPageRoute<void>(
        builder: (_) =>
            ReaderScreen(backend: widget.backend, bookId: book.id),
      ),
    );
    await _load();
  }

  Future<String?> _pickFolder(String title) async {
    try {
      final path = await widget.pickDirectoryFn(dialogTitle: title);
      if (path == null || path.trim().isEmpty) {
        return null;
      }
      return path.trim();
    } catch (error) {
      _showMessage('Could not open folder picker: $error');
      return null;
    }
  }

  Future<String?> _pickTextFile() async {
    try {
      final path = await widget.pickFileFn(
        dialogTitle: 'Select book file',
        allowedExtensions: kBookTextExtensions.toList(),
      );
      if (path == null || path.trim().isEmpty) {
        return null;
      }
      return path.trim();
    } catch (error) {
      _showMessage('Could not open file picker: $error');
      return null;
    }
  }

  Future<void> _showAddOptions() async {
    final mode = await showModalBottomSheet<_AddMode>(
      context: context,
      showDragHandle: true,
      isScrollControlled: true,
      builder: (context) => SafeArea(
        child: SingleChildScrollView(
          child: Column(
            mainAxisSize: MainAxisSize.min,
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: [
              Padding(
                padding: const EdgeInsets.fromLTRB(24, 0, 24, 4),
                child: Text(
                  'Add to shelf',
                  style: Theme.of(context).textTheme.titleLarge,
                ),
              ),
              const _AddSectionLabel('Book'),
              ListTile(
                key: const Key('add-text-book-file-option'),
                leading: const Icon(Icons.description_outlined),
                title: const Text('Add book'),
                subtitle: const Text('Choose a TXT, FB2 or EPUB file'),
                onTap: () => Navigator.pop(context, _AddMode.textFile),
              ),
              ListTile(
                key: const Key('add-text-book-folder-option'),
                leading: const Icon(Icons.folder_copy_outlined),
                title: const Text('Add books from folder'),
                subtitle: const Text(
                  'Find text books recursively inside a folder',
                ),
                onTap: () => Navigator.pop(context, _AddMode.textFolder),
              ),
              const Divider(height: 1),
              const _AddSectionLabel('Audiobook'),
              ListTile(
                key: const Key('add-audio-book-folder-option'),
                leading: const Icon(Icons.headphones_rounded),
                title: const Text('Add audiobook'),
                subtitle: const Text(
                  'Choose one folder of audio files (chapter subfolders allowed)',
                ),
                onTap: () => Navigator.pop(context, _AddMode.audioFolder),
              ),
              ListTile(
                key: const Key('add-audio-book-collection-option'),
                leading: const Icon(Icons.library_music_outlined),
                title: const Text('Add audiobooks from folder'),
                subtitle: const Text(
                  'Each subfolder is one audiobook',
                ),
                onTap: () =>
                    Navigator.pop(context, _AddMode.audioCollection),
              ),
              const SizedBox(height: 8),
            ],
          ),
        ),
      ),
    );
    if (!mounted || mode == null) {
      return;
    }
    switch (mode) {
      case _AddMode.textFile:
        await _addTextBook();
        break;
      case _AddMode.textFolder:
        await _addTextBookFolder();
        break;
      case _AddMode.audioFolder:
        await _addAudioBook();
        break;
      case _AddMode.audioCollection:
        await _addAudioBookCollection();
        break;
    }
  }

  Future<void> _addTextBook() async {
    final path = await _pickTextFile();
    if (!mounted || path == null) {
      return;
    }
    if (!isSupportedTextFile(path)) {
      _showMessage('Unsupported book file. Choose a TXT, FB2 or EPUB file.');
      return;
    }

    final result = await showDialog<_BookFormResult>(
      context: context,
      builder: (_) => _BookFormDialog(
        initialPath: path,
        pathLabel: 'Book file',
        dialogTitle: 'Add a book',
        confirmLabel: 'Add book',
      ),
    );
    if (!mounted || result == null) {
      return;
    }
    await _addTextBooks(
      [result.path],
      title: result.title,
      author: result.author,
    );
  }

  Future<void> _addTextBookFolder() async {
    final parent = await _pickFolder('Select folder containing text books');
    if (!mounted || parent == null) {
      return;
    }

    List<String> found;
    try {
      found = findTextBooks(parent);
    } catch (error) {
      _showMessage('Could not scan "$parent": $error');
      return;
    }
    if (!mounted) {
      return;
    }
    if (found.isEmpty) {
      _showMessage(
        'No supported text books (TXT, FB2, EPUB) were found inside '
        '"$parent".',
      );
      return;
    }

    final selected = await showDialog<List<String>>(
      context: context,
      builder: (_) => _BookSelectionDialog(
        parentPath: parent,
        paths: found,
        dialogTitle: 'Select books to add',
        itemNoun: 'book',
      ),
    );
    if (!mounted || selected == null || selected.isEmpty) {
      return;
    }
    await _addTextBooks(selected);
  }

  Future<void> _addTextBooks(
    List<String> paths, {
    String title = '',
    String author = '',
  }) async {
    setState(() => _adding = true);
    var added = 0;
    String? singleTitle;
    final failures = <String>[];
    try {
      for (final path in paths) {
        try {
          final book = await widget.backend.addTextBook(
            path,
            title: paths.length == 1 ? title : '',
            author: paths.length == 1 ? author : '',
          );
          added++;
          singleTitle ??= book.displayTitle;
        } catch (error) {
          failures.add('${bookFolderName(path)}: $error');
        }
      }
    } finally {
      if (mounted) {
        setState(() => _adding = false);
      }
    }
    if (!mounted) {
      return;
    }
    await _load();
    if (!mounted) {
      return;
    }
    if (added == 0) {
      final detail = failures.isEmpty ? '' : ' ${failures.first}';
      _showMessage('Could not add book.$detail');
      return;
    }
    if (paths.length == 1) {
      _showMessage('Added "$singleTitle" to the shelf');
      return;
    }
    var message = 'Added $added ${added == 1 ? 'book' : 'books'} to the shelf';
    if (failures.isNotEmpty) {
      message += ' • ${failures.length} failed';
    }
    _showMessage(message);
  }

  Future<void> _addAudioBook() async {
    final path = await _pickFolder('Select audiobook folder');
    if (!mounted || path == null) {
      return;
    }
    if (!hasAudioFiles(path)) {
      _showMessage(
        'No supported audio files were found in "$path". '
        'Use Add book for text books.',
      );
      return;
    }

    final result = await showDialog<_BookFormResult>(
      context: context,
      builder: (_) => _BookFormDialog(
        initialPath: path,
        pathLabel: 'Audiobook folder',
        dialogTitle: 'Add an audiobook',
        confirmLabel: 'Add audio book',
      ),
    );
    if (!mounted || result == null) {
      return;
    }
    await _addSingleAudioBook(result);
  }

  Future<void> _addAudioBookCollection() async {
    final parent = await _pickFolder('Select folder containing audiobooks');
    if (!mounted || parent == null) {
      return;
    }
    if (hasDirectAudioFiles(parent)) {
      _showMessage(
        'This folder contains audio files directly. '
        'Use Add audiobook to add it as one audiobook.',
      );
      return;
    }

    List<String> found;
    try {
      found = findAudioBooksInFolder(parent);
    } catch (error) {
      _showMessage('Could not scan "$parent": $error');
      return;
    }
    if (!mounted) {
      return;
    }
    if (found.isEmpty) {
      _showMessage(
        'No audiobook subfolders were found inside "$parent". '
        'Each subfolder should contain audio files (chapter subfolders are '
        'allowed).',
      );
      return;
    }

    final selected = await showDialog<List<String>>(
      context: context,
      builder: (_) => _BookSelectionDialog(
        parentPath: parent,
        paths: found,
        dialogTitle: 'Select audiobooks to add',
        itemNoun: 'audiobook',
      ),
    );
    if (!mounted || selected == null || selected.isEmpty) {
      return;
    }
    await _addAudioBooks(selected);
  }

  Future<void> _addSingleAudioBook(_BookFormResult result) async {
    setState(() => _adding = true);
    try {
      final book = await widget.backend.addBook(
        result.path,
        title: result.title,
        author: result.author,
      );
      if (!mounted) {
        return;
      }

      OpenedBook? opened;
      LanguageDetectionInfo detection =
          const LanguageDetectionInfo.undetermined();
      String? detectError;
      try {
        opened = await widget.backend.openBook(book.id);
        try {
          detection = await opened.detectLanguage();
        } catch (error) {
          detectError = error.toString();
        }
      } catch (error) {
        detectError = error.toString();
      }
      if (!mounted) {
        await opened?.close();
        return;
      }

      final chosen = await showDialog<String>(
        context: context,
        builder: (_) =>
            _LanguageDialog(detection: detection, error: detectError),
      );
      if (chosen != null && opened != null) {
        try {
          await opened.setLanguage(chosen);
        } catch (error) {
          _showMessage('Could not save book language: $error');
        }
      }
      await opened?.close();

      if (!mounted) {
        return;
      }
      await _load();
      _showMessage('Added "${book.displayTitle}" to the shelf');
    } catch (error) {
      _showMessage('Could not add audiobook: $error');
    } finally {
      if (mounted) {
        setState(() => _adding = false);
      }
    }
  }

  Future<void> _addAudioBooks(List<String> folders) async {
    setState(() => _adding = true);
    var added = 0;
    var undetermined = 0;
    final failures = <String>[];
    try {
      for (final path in folders) {
        try {
          final book = await widget.backend.addBook(path);
          added++;
          try {
            final opened = await widget.backend.openBook(book.id);
            try {
              final detection = await opened.detectLanguage();
              if (!detection.determined) {
                undetermined++;
              }
            } catch (_) {
              // Detection can fail when no model is configured; the book is
              // still added and can be synchronized later.
            } finally {
              await opened.close();
            }
          } catch (_) {
            // Keep adding the remaining books even if one cannot be opened.
          }
        } catch (error) {
          failures.add('${bookFolderName(path)}: $error');
        }
      }
    } finally {
      if (mounted) {
        setState(() => _adding = false);
      }
    }
    if (!mounted) {
      return;
    }
    await _load();
    if (!mounted) {
      return;
    }
    if (added == 0) {
      final detail = failures.isEmpty ? '' : ' ${failures.first}';
      _showMessage('Could not add audiobooks from this folder.$detail');
      return;
    }
    var message =
        'Added $added ${added == 1 ? 'audiobook' : 'audiobooks'} to the shelf';
    if (undetermined > 0) {
      message += ' • $undetermined need a language';
    }
    if (failures.isNotEmpty) {
      message += ' • ${failures.length} failed';
    }
    _showMessage(message);
  }

  Future<void> _editBook(LibraryBook book) async {
    final result = await showDialog<_BookFormResult>(
      context: context,
      builder: (_) => _BookFormDialog(
        initialPath: book.bookDir,
        initialTitle: book.title,
        initialAuthor: book.author,
        editing: true,
      ),
    );
    if (result == null) {
      return;
    }
    try {
      await widget.backend.updateBook(book.id, result.title, result.author);
      await _load();
    } catch (error) {
      _showMessage('Could not update book: $error');
    }
  }

  Future<void> _removeBook(LibraryBook book) async {
    final confirmed = await showDialog<bool>(
      context: context,
      builder: (context) => AlertDialog(
        title: const Text('Remove from shelf?'),
        content: Text(
          'Remove "${book.displayTitle}" from the library registry? '
          'The files on disk are not deleted.',
        ),
        actions: [
          TextButton(
            onPressed: () => Navigator.pop(context, false),
            child: const Text('Cancel'),
          ),
          FilledButton(
            onPressed: () => Navigator.pop(context, true),
            child: const Text('Remove'),
          ),
        ],
      ),
    );
    if (confirmed != true) {
      return;
    }
    try {
      await widget.backend.removeBook(book.id);
      await _load();
      _showMessage('Removed "${book.displayTitle}" from the shelf');
    } catch (error) {
      _showMessage('Could not remove book: $error');
    }
  }

  @override
  Widget build(BuildContext context) {
    return Scaffold(
      appBar: AppBar(
        title: const Row(
          children: [
            Icon(Icons.auto_stories_rounded),
            SizedBox(width: 10),
            Text('Reader'),
          ],
        ),
        actions: [
          IconButton(
            onPressed: _loading ? null : _load,
            tooltip: 'Refresh library',
            icon: const Icon(Icons.refresh_rounded),
          ),
          const SizedBox(width: 8),
        ],
      ),
      floatingActionButton: FloatingActionButton.extended(
        onPressed: _adding ? null : _showAddOptions,
        icon: Icon(
          _adding ? Icons.hourglass_top_rounded : Icons.add_rounded,
        ),
        label: Text(_adding ? 'Adding…' : 'Add book'),
      ),
      body: _buildBody(context),
    );
  }

  Widget _buildBody(BuildContext context) {
    if (_loading) {
      return const Center(child: CircularProgressIndicator());
    }
    final error = _error;
    if (error != null) {
      return _MessageState(
        icon: Icons.error_outline_rounded,
        title: 'Could not load library',
        message: error,
        actionLabel: 'Try again',
        onAction: _load,
      );
    }
    if (_books.isEmpty) {
      return _MessageState(
        icon: Icons.library_add_rounded,
        title: 'Your shelf is empty',
        message:
            'Add a folder containing audiobook files and, optionally, a text '
            'file (TXT, FB2 or EPUB) to start reading and listening.',
        actionLabel: 'Add book',
        onAction: _adding ? null : _showAddOptions,
      );
    }

    final theme = Theme.of(context);
    return CustomScrollView(
      slivers: [
        SliverPadding(
          padding: const EdgeInsets.fromLTRB(24, 8, 24, 12),
          sliver: SliverToBoxAdapter(
            child: Text(
              '${_books.length} ${_books.length == 1 ? 'book' : 'books'} on your shelf',
              style: theme.textTheme.bodyMedium?.copyWith(
                color: theme.colorScheme.onSurfaceVariant,
              ),
            ),
          ),
        ),
        SliverPadding(
          padding: const EdgeInsets.fromLTRB(24, 0, 24, 96),
          sliver: SliverGrid(
            gridDelegate: const SliverGridDelegateWithMaxCrossAxisExtent(
              maxCrossAxisExtent: 250,
              mainAxisExtent: 238,
              crossAxisSpacing: 16,
              mainAxisSpacing: 16,
            ),
            delegate: SliverChildBuilderDelegate(
              (context, index) {
                final book = _books[index];
                return _BookCard(
                  book: book,
                  onOpen: () => _openBook(book),
                  onEdit: () => _editBook(book),
                  onRemove: () => _removeBook(book),
                );
              },
              childCount: _books.length,
            ),
          ),
        ),
      ],
    );
  }
}

class _BookCard extends StatelessWidget {
  const _BookCard({
    required this.book,
    required this.onOpen,
    required this.onEdit,
    required this.onRemove,
  });

  final LibraryBook book;
  final VoidCallback onOpen;
  final VoidCallback onEdit;
  final VoidCallback onRemove;

  static const _gradients = [
    [Color(0xFF3B5B92), Color(0xFF6E8FC7)],
    [Color(0xFF7A4F8F), Color(0xFFB085C6)],
    [Color(0xFF2F7D6B), Color(0xFF6DB39E)],
    [Color(0xFF9A5B3F), Color(0xFFD29A78)],
    [Color(0xFF4B4F7A), Color(0xFF8589BF)],
  ];

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    final scheme = theme.colorScheme;
    final gradient = _gradients[book.displayTitle.hashCode.abs() % _gradients.length];
    final initial = book.displayTitle.trim().isNotEmpty
        ? book.displayTitle.trim().substring(0, 1).toUpperCase()
        : '?';

    return Card(
      elevation: 0,
      clipBehavior: Clip.antiAlias,
      color: scheme.surfaceContainerLow,
      shape: RoundedRectangleBorder(
        borderRadius: BorderRadius.circular(20),
        side: BorderSide(color: scheme.outlineVariant.withValues(alpha: 0.45)),
      ),
      child: InkWell(
        onTap: onOpen,
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.stretch,
          children: [
            Expanded(
              child: Stack(
                children: [
                  DecoratedBox(
                    decoration: BoxDecoration(
                      gradient: LinearGradient(
                        begin: Alignment.topLeft,
                        end: Alignment.bottomRight,
                        colors: gradient,
                      ),
                    ),
                    child: Center(
                      child: Text(
                        initial,
                        style: theme.textTheme.displayMedium?.copyWith(
                          color: Colors.white.withValues(alpha: 0.9),
                          fontWeight: FontWeight.w700,
                        ),
                      ),
                    ),
                  ),
                  Positioned(
                    top: 4,
                    right: 4,
                    child: PopupMenuButton<String>(
                      tooltip: 'Book actions',
                      icon: const Icon(Icons.more_horiz_rounded,
                          color: Colors.white),
                      onSelected: (value) {
                        if (value == 'edit') {
                          onEdit();
                        } else if (value == 'remove') {
                          onRemove();
                        }
                      },
                      itemBuilder: (_) => const [
                        PopupMenuItem(
                          value: 'edit',
                          child: Text('Edit details'),
                        ),
                        PopupMenuItem(
                          value: 'remove',
                          child: Text('Remove from shelf'),
                        ),
                      ],
                    ),
                  ),
                ],
              ),
            ),
            Padding(
              padding: const EdgeInsets.fromLTRB(14, 12, 14, 12),
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: [
                  Text(
                    book.displayTitle,
                    maxLines: 1,
                    overflow: TextOverflow.ellipsis,
                    style: theme.textTheme.titleMedium?.copyWith(
                      fontWeight: FontWeight.w600,
                    ),
                  ),
                  const SizedBox(height: 2),
                  Text(
                    book.author.isEmpty ? 'Unknown author' : book.author,
                    maxLines: 1,
                    overflow: TextOverflow.ellipsis,
                    style: theme.textTheme.bodySmall?.copyWith(
                      color: scheme.onSurfaceVariant,
                    ),
                  ),
                ],
              ),
            ),
          ],
        ),
      ),
    );
  }
}

class _LanguageDialog extends StatefulWidget {
  const _LanguageDialog({required this.detection, this.error});

  final LanguageDetectionInfo detection;
  final String? error;

  @override
  State<_LanguageDialog> createState() => _LanguageDialogState();
}

class _LanguageDialogState extends State<_LanguageDialog> {
  bool _editing = false;
  late String _selected = widget.detection.language.isNotEmpty
      ? widget.detection.language
      : (widget.error != null ? 'en' : 'en');

  @override
  Widget build(BuildContext context) {
    final detection = widget.detection;
    return AlertDialog(
      title: Text(_editing
          ? 'Choose language'
          : detection.determined
              ? 'Language detected'
              : 'Language not detected'),
      content: SizedBox(
        width: 420,
        child: _editing ? _buildSelector() : _buildSummary(detection),
      ),
      actions: _editing
          ? [
              TextButton(
                onPressed: () => Navigator.pop(context),
                child: const Text('Cancel'),
              ),
              FilledButton(
                onPressed: () => Navigator.pop(context, _selected),
                child: const Text('Save'),
              ),
            ]
          : detection.determined
              ? [
                  TextButton(
                    onPressed: () => setState(() => _editing = true),
                    child: const Text('Change'),
                  ),
                  FilledButton(
                    onPressed: () => Navigator.pop(context),
                    child: const Text('OK'),
                  ),
                ]
              : [
                  TextButton(
                    onPressed: () => Navigator.pop(context),
                    child: const Text('Skip'),
                  ),
                  FilledButton(
                    onPressed: () => setState(() => _editing = true),
                    child: const Text('Choose language'),
                  ),
                ],
    );
  }

  Widget _buildSummary(LanguageDetectionInfo detection) {
    if (detection.determined && detection.language.isNotEmpty) {
      return Column(
        crossAxisAlignment: CrossAxisAlignment.start,
        mainAxisSize: MainAxisSize.min,
        children: [
          Text('Detected language: ${languageDisplayName(detection.language)}'),
          const SizedBox(height: 8),
          const Text(
            'This language will be used to transcribe and synchronize the book. '
            'You can change it if the detection is wrong.',
          ),
        ],
      );
    }
    return Column(
      crossAxisAlignment: CrossAxisAlignment.start,
      mainAxisSize: MainAxisSize.min,
      children: [
        const Text(
          "We couldn't reliably determine this book's language. "
          'Please choose it manually.',
        ),
        if (widget.error != null) ...[
          const SizedBox(height: 8),
          Text(
            widget.error!,
            style: Theme.of(context).textTheme.bodySmall,
          ),
        ],
      ],
    );
  }

  Widget _buildSelector() {
    final codes = <String>['', ...kLanguageNames.keys];
    if (!codes.contains(_selected)) {
      codes.add(_selected);
    }
    return DropdownButtonFormField<String>(
      key: const Key('book-language-selector'),
      initialValue: _selected,
      decoration: const InputDecoration(labelText: 'Book language'),
      items: codes
          .map((code) => DropdownMenuItem<String>(
                value: code,
                child: Text(code.isEmpty
                    ? 'Auto-detect'
                    : languageDisplayName(code)),
              ))
          .toList(),
      onChanged: (value) {
        if (value != null) {
          setState(() => _selected = value);
        }
      },
    );
  }
}

class _BookFormResult {
  const _BookFormResult(this.path, this.title, this.author);
  final String path;
  final String title;
  final String author;
}

class _BookFormDialog extends StatefulWidget {
  const _BookFormDialog({
    this.initialPath = '',
    this.initialTitle = '',
    this.initialAuthor = '',
    this.editing = false,
    this.pathLabel = 'Book folder',
    this.dialogTitle = 'Add a book',
    this.confirmLabel = 'Add book',
  });

  final String initialPath;
  final String initialTitle;
  final String initialAuthor;
  final bool editing;
  final String pathLabel;
  final String dialogTitle;
  final String confirmLabel;

  @override
  State<_BookFormDialog> createState() => _BookFormDialogState();
}

class _BookFormDialogState extends State<_BookFormDialog> {
  final _formKey = GlobalKey<FormState>();
  late final TextEditingController _titleController =
      TextEditingController(text: widget.initialTitle);
  late final TextEditingController _authorController =
      TextEditingController(text: widget.initialAuthor);

  @override
  void dispose() {
    _titleController.dispose();
    _authorController.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final scheme = Theme.of(context).colorScheme;
    return AlertDialog(
      title: Text(
        widget.editing ? 'Edit book details' : widget.dialogTitle,
      ),
      content: SizedBox(
        width: 460,
        child: Form(
          key: _formKey,
          child: Column(
            mainAxisSize: MainAxisSize.min,
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: [
              Container(
                padding: const EdgeInsets.all(12),
                decoration: BoxDecoration(
                  color: scheme.surfaceContainerHighest.withValues(alpha: 0.55),
                  borderRadius: BorderRadius.circular(14),
                ),
                child: Column(
                  crossAxisAlignment: CrossAxisAlignment.start,
                  children: [
                    Text(
                      widget.pathLabel,
                      style: Theme.of(context).textTheme.labelMedium?.copyWith(
                            color: scheme.onSurfaceVariant,
                          ),
                    ),
                    const SizedBox(height: 4),
                    SelectableText(
                      widget.initialPath,
                      style: Theme.of(context).textTheme.bodyMedium,
                    ),
                  ],
                ),
              ),
              const SizedBox(height: 12),
              TextFormField(
                controller: _titleController,
                autofocus: true,
                decoration: const InputDecoration(
                  labelText: 'Title (optional)',
                ),
              ),
              const SizedBox(height: 12),
              TextFormField(
                controller: _authorController,
                decoration: const InputDecoration(
                  labelText: 'Author (optional)',
                ),
              ),
            ],
          ),
        ),
      ),
      actions: [
        TextButton(
          onPressed: () => Navigator.pop(context),
          child: const Text('Cancel'),
        ),
        FilledButton(
          onPressed: () {
            Navigator.pop(
              context,
              _BookFormResult(
                widget.initialPath,
                _titleController.text.trim(),
                _authorController.text.trim(),
              ),
            );
          },
          child: Text(widget.editing ? 'Save' : widget.confirmLabel),
        ),
      ],
    );
  }
}

class _BookSelectionDialog extends StatefulWidget {
  const _BookSelectionDialog({
    required this.parentPath,
    required this.paths,
    required this.dialogTitle,
    required this.itemNoun,
  });

  final String parentPath;
  final List<String> paths;
  final String dialogTitle;
  final String itemNoun;

  @override
  State<_BookSelectionDialog> createState() => _BookSelectionDialogState();
}

class _BookSelectionDialogState extends State<_BookSelectionDialog> {
  late final Set<int> _selected = {
    for (var i = 0; i < widget.paths.length; i++) i,
  };

  String _plural(int count) {
    if (widget.itemNoun == 'audiobook') {
      return count == 1 ? 'audiobook' : 'audiobooks';
    }
    return count == 1 ? 'book' : 'books';
  }

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    return AlertDialog(
      title: Text(widget.dialogTitle),
      content: SizedBox(
        width: 460,
        child: Column(
          mainAxisSize: MainAxisSize.min,
          crossAxisAlignment: CrossAxisAlignment.start,
          children: [
            Text(
              'Found ${widget.paths.length} '
              '${_plural(widget.paths.length)} in ${widget.parentPath}',
              style: theme.textTheme.bodyMedium?.copyWith(
                color: theme.colorScheme.onSurfaceVariant,
              ),
            ),
            const SizedBox(height: 8),
            Flexible(
              child: ConstrainedBox(
                constraints: const BoxConstraints(maxHeight: 360),
                child: ListView.builder(
                  shrinkWrap: true,
                  itemCount: widget.paths.length,
                  itemBuilder: (context, index) {
                    final path = widget.paths[index];
                    return CheckboxListTile(
                      key: ValueKey('book-folder-option-$index'),
                      value: _selected.contains(index),
                      onChanged: (value) {
                        setState(() {
                          if (value ?? false) {
                            _selected.add(index);
                          } else {
                            _selected.remove(index);
                          }
                        });
                      },
                      title: Text(bookFolderName(path)),
                      subtitle: Text(
                        path,
                        maxLines: 1,
                        overflow: TextOverflow.ellipsis,
                      ),
                      controlAffinity: ListTileControlAffinity.leading,
                    );
                  },
                ),
              ),
            ),
          ],
        ),
      ),
      actions: [
        TextButton(
          onPressed: () => Navigator.pop(context),
          child: const Text('Cancel'),
        ),
        FilledButton(
          onPressed: _selected.isEmpty
              ? null
              : () {
                  final indices = _selected.toList()..sort();
                  Navigator.pop(
                    context,
                    [for (final index in indices) widget.paths[index]],
                  );
                },
          child: Text(
            'Add ${_selected.length} ${_plural(_selected.length)}',
          ),
        ),
      ],
    );
  }
}

class _AddSectionLabel extends StatelessWidget {
  const _AddSectionLabel(this.label);

  final String label;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    return Padding(
      padding: const EdgeInsets.fromLTRB(24, 12, 24, 4),
      child: Text(
        label.toUpperCase(),
        style: theme.textTheme.labelMedium?.copyWith(
          color: theme.colorScheme.primary,
          fontWeight: FontWeight.w700,
          letterSpacing: 0.8,
        ),
      ),
    );
  }
}

enum _AddMode { textFile, textFolder, audioFolder, audioCollection }

class _MessageState extends StatelessWidget {
  const _MessageState({
    required this.icon,
    required this.title,
    required this.message,
    required this.actionLabel,
    required this.onAction,
  });

  final IconData icon;
  final String title;
  final String message;
  final String actionLabel;
  final VoidCallback? onAction;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    return Center(
      child: ConstrainedBox(
        constraints: const BoxConstraints(maxWidth: 440),
        child: Padding(
          padding: const EdgeInsets.all(32),
          child: Column(
            mainAxisSize: MainAxisSize.min,
            children: [
              Icon(icon, size: 56, color: theme.colorScheme.primary),
              const SizedBox(height: 16),
              Text(title, style: theme.textTheme.titleLarge),
              const SizedBox(height: 8),
              Text(
                message,
                textAlign: TextAlign.center,
                style: theme.textTheme.bodyMedium?.copyWith(
                  color: theme.colorScheme.onSurfaceVariant,
                ),
              ),
              const SizedBox(height: 20),
              FilledButton.icon(
                onPressed: onAction,
                icon: const Icon(Icons.add_rounded),
                label: Text(actionLabel),
              ),
            ],
          ),
        ),
      ),
    );
  }
}
