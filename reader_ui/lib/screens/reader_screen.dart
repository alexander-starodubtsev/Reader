import 'dart:async';
import 'dart:convert';

import 'package:material_ui/material_ui.dart';

import '../backend.dart';
import '../models.dart';
import '../widgets/playback_bar.dart';
import '../widgets/search_panel.dart';

/// Reading view with virtualized text blocks, search, playback and sync highlight.
class ReaderScreen extends StatefulWidget {
  const ReaderScreen({
    super.key,
    required this.backend,
    required this.bookId,
  });

  final ReaderBackend backend;
  final int bookId;

  @override
  State<ReaderScreen> createState() => _ReaderScreenState();
}

class _ReaderScreenState extends State<ReaderScreen> {
  static const _pollInterval = Duration(milliseconds: 200);

  OpenedBook? _book;
  BookInfo? _info;
  List<TextBlockNode> _blocks = const [];
  PlaybackInfo _playback = const PlaybackInfo(
    state: 'stopped',
    position: 0,
    duration: 0,
    hasAudio: false,
  );
  SyncSnapshot? _sync;
  SyncProgressInfo _syncProgress = const SyncProgressInfo.unavailable();
  JobStats _jobs = const JobStats(
    pending: 0,
    running: 0,
    workers: 0,
    activeBook: '',
  );
  TextPosition? _lastTextPosition;

  bool _loading = true;
  String? _loadError;
  bool _polling = false;
  Timer? _pollTimer;

  final ScrollController _scrollController = ScrollController();
  final GlobalKey _focusKey = GlobalKey();
  int? _focusBlockId;
  DateTime? _lastSyncRequest;
  DateTime? _lastAudioSave;

  @override
  void initState() {
    super.initState();
    _load();
    _pollTimer = Timer.periodic(_pollInterval, (_) => _pollOnce());
  }

  @override
  void dispose() {
    _pollTimer?.cancel();
    final book = _book;
    _book = null;
    if (book != null) {
      final position = _playback.position;
      unawaited(() async {
        try {
          await book.saveAudioPosition(position);
        } catch (_) {}
        try {
          await book.close();
        } catch (_) {}
      }());
    }
    _scrollController.dispose();
    super.dispose();
  }

  Future<void> _load() async {
    setState(() {
      _loading = true;
      _loadError = null;
    });
    OpenedBook? opened;
    try {
      opened = await widget.backend.openBook(widget.bookId);
      final book = opened;
      final info = await book.info();
      final blocks =
          info.hasText ? await book.blocks() : const <TextBlockNode>[];

      double? restoreAudio;
      if (info.hasAudio) {
        final saved = await book.loadAudioPosition();
        if (saved > 0 && saved < info.duration) {
          restoreAudio = saved;
          await book.seek(saved);
        }
      }

      int? restoreBlockId;
      final savedText = info.textPosition;
      final initialTextPosition = savedText ??
          (blocks.isEmpty
              ? null
              : TextPosition(
                  nodeId: blocks.first.id,
                  tokenIndex: -1,
                  globalTokenIndex: -1,
                  charOffset: blocks.first.displayStart,
                ));
      if (savedText != null && blocks.isNotEmpty) {
        int candidate = savedText.nodeId;
        if (!blocks.any((block) => block.id == candidate)) {
          try {
            final node = await book.node(savedText.nodeId);
            if (node != null) {
              candidate = node.parentId > 0 ? node.parentId : node.id;
            }
          } catch (_) {}
        }
        if (blocks.any((block) => block.id == candidate)) {
          restoreBlockId = candidate;
        }
      }

      final playback = await book.playback();
      if (!mounted) {
        await book.close();
        return;
      }
      setState(() {
        _book = book;
        _info = info;
        _blocks = blocks;
        _playback = playback;
        _sync = null;
        _syncProgress = const SyncProgressInfo.unavailable();
        _lastTextPosition = initialTextPosition;
        _loading = false;
      });

      if (restoreAudio != null) {
        unawaited(_requestSyncAround(restoreAudio, priority: 0));
      }
      if (restoreBlockId != null) {
        WidgetsBinding.instance.addPostFrameCallback((_) {
          if (mounted) {
            _jumpToBlockId(restoreBlockId!, animate: false);
          }
        });
      }
    } catch (error) {
      if (opened != null) {
        try {
          await opened.close();
        } catch (_) {}
      }
      if (!mounted) {
        return;
      }
      setState(() {
        _loadError = error.toString();
        _loading = false;
      });
    }
  }

  Future<void> _pollOnce() async {
    if (_polling) {
      return;
    }
    final book = _book;
    if (book == null) {
      return;
    }
    _polling = true;
    try {
      await widget.backend.pollEvents();
      final playback = await book.playback();
      SyncSnapshot? snapshot = _sync;
      if (playback.hasAudio) {
        snapshot = await book.syncSnapshot(
          playback.position,
          includeTentative: true,
        );
      }
      var jobs = _jobs;
      try {
        jobs = await widget.backend.jobStats();
      } catch (_) {}
      var syncProgress = _syncProgress;
      try {
        syncProgress = await book.syncProgress();
      } catch (_) {}

      final now = DateTime.now();
      if (playback.hasAudio && playback.isPlaying) {
        if (_lastAudioSave == null ||
            now.difference(_lastAudioSave!) > const Duration(seconds: 5)) {
          _lastAudioSave = now;
          await book.saveAudioPosition(playback.position);
        }
        if (_lastSyncRequest == null ||
            now.difference(_lastSyncRequest!) > const Duration(seconds: 10)) {
          _lastSyncRequest = now;
          await book.setFocusAudio(playback.position, playing: true);
        }
      }

      if (!mounted) {
        return;
      }
      final positionChanged =
          (playback.position - _playback.position).abs() > 0.005;
      final stateChanged = playback.state != _playback.state ||
          playback.hasAudio != _playback.hasAudio ||
          (playback.duration - _playback.duration).abs() > 0.01;
      final jobsChanged = jobs.busy != _jobs.busy ||
          jobs.pending != _jobs.pending ||
          jobs.running != _jobs.running;
      final progressChanged =
          syncProgress.state != _syncProgress.state ||
              syncProgress.complete != _syncProgress.complete ||
              (syncProgress.fraction - _syncProgress.fraction).abs() > 0.005;
      final sentenceChanged =
          snapshot?.sentence?.id != _sync?.sentence?.id ||
              snapshot?.anchorCount != _sync?.anchorCount ||
              snapshot?.position?.nodeId != _sync?.position?.nodeId;

      if (positionChanged ||
          stateChanged ||
          jobsChanged ||
          progressChanged ||
          sentenceChanged) {
        setState(() {
          _playback = playback;
          _jobs = jobs;
          _syncProgress = syncProgress;
          if (snapshot != null) {
            _sync = snapshot;
          }
        });
      }
    } catch (_) {
      // Transient polling failures (for example while closing) are ignored.
    } finally {
      _polling = false;
    }
  }

  void _showMessage(String message) {
    if (!mounted) {
      return;
    }
    ScaffoldMessenger.of(context)
      ..hideCurrentSnackBar()
      ..showSnackBar(SnackBar(content: Text(message)));
  }

  Future<void> _requestSyncAround(double seconds, {int priority = 1}) async {
    final book = _book;
    if (book == null) {
      return;
    }
    final now = DateTime.now();
    if (priority > 0 &&
        _lastSyncRequest != null &&
        now.difference(_lastSyncRequest!) < const Duration(seconds: 8)) {
      return;
    }
    _lastSyncRequest = now;
    try {
      if (priority == 0) {
        await book.requestSyncAroundAudio(seconds);
      } else {
        await book.setFocusAudio(seconds, playing: _playback.isPlaying);
      }
    } catch (_) {
      // Missing whisper model path simply leaves sync inactive for now.
    }
  }

  Future<void> _saveTextPosition(TextPosition position) async {
    final book = _book;
    if (book == null) {
      return;
    }
    _lastTextPosition = position;
    try {
      await book.saveTextPosition(position);
    } catch (_) {}
  }

  Future<void> _synchronizeHere() async {
    final book = _book;
    final position = _lastTextPosition;
    if (book == null || position == null) {
      return;
    }
    try {
      await book.requestSyncAt(position);
      _lastSyncRequest = DateTime.now();
      _showMessage('Synchronizing around the current position');
    } catch (error) {
      _showMessage('Could not start sync: $error');
    }
  }

  Future<void> _togglePlayback() async {
    final book = _book;
    if (book == null || _info?.hasAudio != true) {
      return;
    }
    try {
      await book.togglePlayPause();
      final playback = await book.playback();
      if (mounted) {
        setState(() => _playback = playback);
      }
      if (playback.isPlaying) {
        await _requestSyncAround(playback.position, priority: 1);
      } else {
        await book.saveAudioPosition(playback.position);
      }
    } catch (error) {
      _showMessage('Playback failed: $error');
    }
  }

  Future<void> _seekTo(double seconds) async {
    final book = _book;
    if (book == null || _info?.hasAudio != true) {
      return;
    }
    try {
      await book.seek(seconds);
      final playback = await book.playback();
      if (mounted) {
        setState(() => _playback = playback);
      }
      await _requestSyncAround(seconds, priority: 0);
    } catch (error) {
      _showMessage('Could not seek: $error');
    }
  }

  Future<void> _stopPlayback() async {
    final book = _book;
    if (book == null || _info?.hasAudio != true) {
      return;
    }
    try {
      await book.stop();
      final playback = await book.playback();
      if (mounted) {
        setState(() => _playback = playback);
      }
      await book.saveAudioPosition(0);
    } catch (error) {
      _showMessage('Could not stop playback: $error');
    }
  }

  Future<void> _openSearch() async {
    final book = _book;
    if (book == null) {
      return;
    }
    final hit = await showModalBottomSheet<SearchHitInfo>(
      context: context,
      isScrollControlled: true,
      useSafeArea: true,
      backgroundColor: Theme.of(context).colorScheme.surface,
      shape: const RoundedRectangleBorder(
        borderRadius: BorderRadius.vertical(top: Radius.circular(24)),
      ),
      builder: (_) => SearchPanel(book: book),
    );
    if (hit != null && mounted) {
      await _jumpToSearchHit(hit);
    }
  }

  Future<void> _jumpToSearchHit(SearchHitInfo hit) async {
    final book = _book;
    if (book == null) {
      return;
    }
    final targetId = hit.parentId > 0 ? hit.parentId : hit.nodeId;
    var index = _blocks.indexWhere((block) => block.id == targetId);
    if (index < 0) {
      index = _blocks.indexWhere(
        (block) =>
            block.displayStart <= hit.displayStart &&
            block.displayEnd >= hit.displayEnd,
      );
    }
    if (index >= 0) {
      _jumpToBlockIndex(index, animate: true);
    }
    final position = TextPosition(
      nodeId: hit.nodeId,
      tokenIndex: hit.tokenIndex,
      globalTokenIndex: hit.globalTokenIndex,
      charOffset: hit.displayStart,
    );
    await _saveTextPosition(position);
    if (_info?.hasAudio != true) {
      return;
    }
    try {
      final seconds = await book.audioTimeForTextOffset(
        hit.displayStart,
        includeTentative: true,
      );
      if (!seconds.isFinite) {
        try {
          await book.requestSyncAt(position);
          _showMessage('Synchronizing this passage…');
        } catch (_) {
          _showMessage('Sync has not mapped this passage yet');
        }
        return;
      }
      await book.seek(seconds);
      final playback = await book.playback();
      if (mounted) {
        setState(() => _playback = playback);
      }
      await _requestSyncAround(seconds, priority: 0);
    } catch (error) {
      _showMessage('Could not jump audio: $error');
    }
  }

  Future<void> _importTextFlow() async {
    final book = _book;
    if (book == null) {
      return;
    }
    final result = await showDialog<_ImportTextResult>(
      context: context,
      builder: (_) => const _ImportTextDialog(),
    );
    if (result == null) {
      return;
    }
    try {
      await book.importTextFile(result.path, format: result.format);
      try {
        await widget.backend
            .setTextSource(widget.bookId, result.path, format: result.format);
      } catch (_) {}
      final info = await book.info();
      final blocks =
          info.hasText ? await book.blocks() : const <TextBlockNode>[];
      if (!mounted) {
        return;
      }
      setState(() {
        _info = info;
        _blocks = blocks;
        _focusBlockId = null;
      });
      _showMessage('Text imported');
    } catch (error) {
      _showMessage('Could not import text: $error');
    }
  }

  void _jumpToBlockId(int blockId, {bool animate = true}) {
    final index = _blocks.indexWhere((block) => block.id == blockId);
    if (index >= 0) {
      _jumpToBlockIndex(index, animate: animate);
    }
  }

  void _jumpToBlockIndex(int index, {bool animate = true}) {
    if (index < 0 || index >= _blocks.length) {
      return;
    }
    final targetBlock = _blocks[index];
    if (!_scrollController.hasClients) {
      setState(() => _focusBlockId = targetBlock.id);
      return;
    }
    final target = _estimateOffset(index)
        .clamp(0.0, _scrollController.position.maxScrollExtent)
        .toDouble();
    final Future<void> scroll;
    if (animate) {
      scroll = _scrollController.animateTo(
        target,
        duration: const Duration(milliseconds: 240),
        curve: Curves.easeOutCubic,
      );
    } else {
      _scrollController.jumpTo(target);
      scroll = Future<void>.value();
    }
    setState(() => _focusBlockId = targetBlock.id);
    WidgetsBinding.instance.addPostFrameCallback((_) {
      if (!mounted) {
        return;
      }
      final context = _focusKey.currentContext;
      if (context != null && context.mounted) {
        Scrollable.ensureVisible(
          context,
          alignment: 0.15,
          duration: animate ? const Duration(milliseconds: 160) : Duration.zero,
          curve: Curves.easeOutCubic,
        );
      }
    });
    if (animate) {
      unawaited(scroll.then((_) {
        if (!mounted) {
          return;
        }
        final context = _focusKey.currentContext;
        if (context != null && context.mounted) {
          Scrollable.ensureVisible(
            context,
            alignment: 0.15,
            duration: const Duration(milliseconds: 160),
            curve: Curves.easeOutCubic,
          );
        }
      }));
    }
  }

  double _estimateOffset(int index) {
    var total = 0.0;
    for (var i = 0; i < index; i++) {
      final block = _blocks[i];
      final charsPerLine = block.isHeading ? 42 : 66;
      final lines = (block.text.length / charsPerLine).ceil().clamp(1, 500);
      total += block.isHeading ? 16 + lines * 34 + 16 : lines * 30 + 18;
    }
    return total;
  }

  Future<void> _handleTextTap(
    TextBlockNode node,
    Offset localPosition,
    double maxWidth,
    BuildContext context,
  ) async {
    final style = _blockStyle(context, node);
    final painter = TextPainter(
      text: TextSpan(text: node.text, style: style),
      textDirection: Directionality.of(context),
      textScaler: MediaQuery.textScalerOf(context),
    )..layout(maxWidth: maxWidth);
    final position = painter.getPositionForOffset(localPosition);
    final utf16Offset = position.offset.clamp(0, node.text.length);
    final byteOffset =
        utf8.encode(node.text.substring(0, utf16Offset)).length;
    final globalOffset = node.displayStart + byteOffset;

    final book = _book;
    if (book == null) {
      return;
    }
    final tapPosition = TextPosition(
      nodeId: node.id,
      tokenIndex: -1,
      globalTokenIndex: -1,
      charOffset: globalOffset,
    );
    await _saveTextPosition(tapPosition);
    if (_info?.hasAudio != true) {
      return;
    }
    try {
      final seconds = await book.audioTimeForTextOffset(
        globalOffset,
        includeTentative: true,
      );
      if (!seconds.isFinite) {
        try {
          await book.requestSyncAt(tapPosition);
          _showMessage('Synchronizing this passage…');
        } catch (_) {
          _showMessage('No audio mapping for this passage yet');
        }
        return;
      }
      await book.seek(seconds);
      final playback = await book.playback();
      if (mounted) {
        setState(() => _playback = playback);
      }
      await _requestSyncAround(seconds, priority: 0);
    } catch (error) {
      _showMessage('Could not seek audio: $error');
    }
  }

  TextStyle? _blockStyle(BuildContext context, TextBlockNode node) {
    final theme = Theme.of(context);
    if (node.isHeading) {
      return theme.textTheme.headlineSmall?.copyWith(
        fontWeight: FontWeight.w700,
        height: 1.3,
        letterSpacing: -0.2,
      );
    }
    return theme.textTheme.bodyLarge?.copyWith(
      fontSize: 18,
      height: 1.65,
      letterSpacing: 0.1,
    );
  }

  Widget _buildHighlightedText(
    BuildContext context,
    TextBlockNode node,
    SyncSentence sentence,
    TextStyle? style,
  ) {
    final scheme = Theme.of(context).colorScheme;
    final bytes = utf8.encode(node.text);
    var start = sentence.relativeStart.clamp(0, bytes.length);
    var end = sentence.relativeEnd.clamp(start, bytes.length);
    while (start > 0 && start < bytes.length && (bytes[start] & 0xC0) == 0x80) {
      start--;
    }
    while (end < bytes.length && (bytes[end] & 0xC0) == 0x80) {
      end++;
    }
    final before = utf8.decode(bytes.sublist(0, start), allowMalformed: true);
    final hit = utf8.decode(bytes.sublist(start, end), allowMalformed: true);
    final after = utf8.decode(bytes.sublist(end), allowMalformed: true);
    return Text.rich(
      TextSpan(
        style: style,
        children: [
          if (before.isNotEmpty) TextSpan(text: before),
          if (hit.isNotEmpty)
            TextSpan(
              text: hit,
              style: TextStyle(
                backgroundColor: scheme.primaryContainer,
                color: scheme.onPrimaryContainer,
              ),
            ),
          if (after.isNotEmpty) TextSpan(text: after),
        ],
      ),
    );
  }

  Widget _buildBlock(BuildContext context, TextBlockNode node, double maxWidth) {
    final style = _blockStyle(context, node);
    final sentence = _sync?.sentence;
    final hasHighlight = sentence != null &&
        ((sentence.parentId > 0 && sentence.parentId == node.id) ||
            (sentence.parentId == 0 && sentence.id == node.id));

    final text = hasHighlight
        ? _buildHighlightedText(context, node, sentence, style)
        : Text(node.text, style: style);

    final content = Padding(
      padding: EdgeInsets.only(
        bottom: node.isHeading ? 14 : 18,
        top: node.isHeading ? 12 : 0,
      ),
      child: GestureDetector(
        behavior: HitTestBehavior.opaque,
        onTapDown: (details) =>
            _handleTextTap(node, details.localPosition, maxWidth, context),
        child: text,
      ),
    );
    if (_focusBlockId == node.id) {
      return KeyedSubtree(key: _focusKey, child: content);
    }
    return content;
  }

  @override
  Widget build(BuildContext context) {
    final info = _info;
    final title = info?.title.isNotEmpty == true
        ? info!.title
        : (info?.bookDir.split(RegExp(r'[/\\]')).where((p) => p.isNotEmpty).last ??
            'Reader');
    final author = info?.author ?? '';

    return Scaffold(
      appBar: AppBar(
        title: Column(
          crossAxisAlignment: CrossAxisAlignment.start,
          mainAxisSize: MainAxisSize.min,
          children: [
            Text(
              title,
              maxLines: 1,
              overflow: TextOverflow.ellipsis,
              style: Theme.of(context).textTheme.titleMedium?.copyWith(
                    fontWeight: FontWeight.w700,
                  ),
            ),
            if (author.isNotEmpty)
              Text(
                author,
                maxLines: 1,
                overflow: TextOverflow.ellipsis,
                style: Theme.of(context).textTheme.bodySmall?.copyWith(
                      color: Theme.of(context).colorScheme.onSurfaceVariant,
                    ),
              ),
          ],
        ),
        actions: [
          if (_jobs.busy)
            const Padding(
              padding: EdgeInsets.symmetric(horizontal: 8),
              child: SizedBox(
                width: 16,
                height: 16,
                child: CircularProgressIndicator(strokeWidth: 2),
              ),
            ),
          if (_book != null &&
              _info?.hasText == true &&
              _info?.hasAudio == true)
            IconButton(
              tooltip: 'Synchronize here',
              onPressed: _synchronizeHere,
              icon: const Icon(Icons.sync_rounded),
            ),
          if (_book != null)
            IconButton(
              tooltip: 'Import text file',
              onPressed: _importTextFlow,
              icon: const Icon(Icons.note_add_outlined),
            ),
          if (_book != null && _info?.hasText == true)
            IconButton(
              tooltip: 'Search in book',
              onPressed: _openSearch,
              icon: const Icon(Icons.search_rounded),
            ),
          const SizedBox(width: 4),
        ],
      ),
      body: _buildBody(context),
      bottomNavigationBar: _book == null
          ? null
          : PlaybackBar(
              playback: _playback,
              anchorCount: _sync?.anchorCount ?? _info?.anchorCount ?? 0,
              syncBusy: _jobs.busy,
              syncProgress: _syncProgress,
              onPlayPause: _togglePlayback,
              onSeek: _seekTo,
              onStop: _stopPlayback,
            ),
    );
  }

  Widget _buildBody(BuildContext context) {
    final theme = Theme.of(context);
    final scheme = theme.colorScheme;
    if (_loading) {
      return const Center(child: CircularProgressIndicator());
    }
    final error = _loadError;
    if (error != null) {
      return Center(
        child: ConstrainedBox(
          constraints: const BoxConstraints(maxWidth: 420),
          child: Padding(
            padding: const EdgeInsets.all(32),
            child: Column(
              mainAxisSize: MainAxisSize.min,
              children: [
                Icon(Icons.error_outline_rounded,
                    size: 48, color: scheme.error),
                const SizedBox(height: 12),
                Text('Could not open book',
                    style: theme.textTheme.titleLarge),
                const SizedBox(height: 8),
                Text(
                  error,
                  textAlign: TextAlign.center,
                  style: theme.textTheme.bodyMedium
                      ?.copyWith(color: scheme.onSurfaceVariant),
                ),
                const SizedBox(height: 16),
                FilledButton.icon(
                  onPressed: _load,
                  icon: const Icon(Icons.refresh_rounded),
                  label: const Text('Try again'),
                ),
              ],
            ),
          ),
        ),
      );
    }
    if (_info?.hasText != true || _blocks.isEmpty) {
      return Center(
        child: ConstrainedBox(
          constraints: const BoxConstraints(maxWidth: 420),
          child: Padding(
            padding: const EdgeInsets.all(32),
            child: Column(
              mainAxisSize: MainAxisSize.min,
              children: [
                Icon(Icons.menu_book_rounded, size: 56, color: scheme.primary),
                const SizedBox(height: 14),
                Text('No text imported yet', style: theme.textTheme.titleLarge),
                const SizedBox(height: 8),
                Text(
                  'Import a TXT, FB2 or EPUB file to read along with the '
                  'audiobook and enable text search.',
                  textAlign: TextAlign.center,
                  style: theme.textTheme.bodyMedium
                      ?.copyWith(color: scheme.onSurfaceVariant),
                ),
                const SizedBox(height: 18),
                FilledButton.icon(
                  onPressed: _importTextFlow,
                  icon: const Icon(Icons.note_add_outlined),
                  label: const Text('Import text file'),
                ),
              ],
            ),
          ),
        ),
      );
    }
    return Center(
      child: ConstrainedBox(
        constraints: const BoxConstraints(maxWidth: 820),
        child: LayoutBuilder(
          builder: (context, constraints) {
            final horizontalPadding = constraints.maxWidth > 700 ? 32.0 : 22.0;
            final textWidth = constraints.maxWidth - horizontalPadding * 2;
            return ListView.builder(
              controller: _scrollController,
              padding: EdgeInsets.fromLTRB(
                horizontalPadding,
                16,
                horizontalPadding,
                48,
              ),
              itemCount: _blocks.length,
              itemBuilder: (context, index) =>
                  _buildBlock(context, _blocks[index], textWidth),
            );
          },
        ),
      ),
    );
  }
}

class _ImportTextResult {
  const _ImportTextResult(this.path, this.format);
  final String path;
  final String format;
}

class _ImportTextDialog extends StatefulWidget {
  const _ImportTextDialog();

  @override
  State<_ImportTextDialog> createState() => _ImportTextDialogState();
}

class _ImportTextDialogState extends State<_ImportTextDialog> {
  final _formKey = GlobalKey<FormState>();
  final _pathController = TextEditingController();
  final _formatController = TextEditingController();

  @override
  void dispose() {
    _pathController.dispose();
    _formatController.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    return AlertDialog(
      title: const Text('Import text file'),
      content: SizedBox(
        width: 440,
        child: Form(
          key: _formKey,
          child: Column(
            mainAxisSize: MainAxisSize.min,
            children: [
              TextFormField(
                controller: _pathController,
                autofocus: true,
                decoration: const InputDecoration(
                  labelText: 'Text file path',
                  hintText: '/home/user/books/my-book/book.txt',
                ),
                validator: (value) {
                  if (value == null || value.trim().isEmpty) {
                    return 'Enter the text file path';
                  }
                  return null;
                },
              ),
              const SizedBox(height: 12),
              TextFormField(
                controller: _formatController,
                decoration: const InputDecoration(
                  labelText: 'Format (optional)',
                  hintText: 'txt, fb2 or epub — auto-detected if empty',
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
            if (_formKey.currentState?.validate() ?? false) {
              Navigator.pop(
                context,
                _ImportTextResult(
                  _pathController.text.trim(),
                  _formatController.text.trim(),
                ),
              );
            }
          },
          child: const Text('Import'),
        ),
      ],
    );
  }
}
