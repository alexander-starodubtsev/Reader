import 'dart:async';

import 'package:material_ui/material_ui.dart';

import '../backend.dart';
import '../models.dart';

/// Debounced in-book full-text search sheet backed by FTS5.
class SearchPanel extends StatefulWidget {
  const SearchPanel({super.key, required this.book});

  final OpenedBook book;

  @override
  State<SearchPanel> createState() => _SearchPanelState();
}

class _SearchPanelState extends State<SearchPanel> {
  final TextEditingController _controller = TextEditingController();
  Timer? _debounce;
  bool _loading = false;
  bool _prefix = false;
  bool _relevance = false;
  String? _error;
  SearchResponseInfo? _response;
  final List<SearchHitInfo> _hits = [];

  @override
  void dispose() {
    _debounce?.cancel();
    _controller.dispose();
    super.dispose();
  }

  void _onQueryChanged(String value) {
    _debounce?.cancel();
    _debounce = Timer(const Duration(milliseconds: 280), _search);
    setState(() {});
  }

  Future<void> _search({bool loadMore = false}) async {
    final query = _controller.text.trim();
    if (query.isEmpty) {
      setState(() {
        _hits.clear();
        _response = null;
        _error = null;
        _loading = false;
      });
      return;
    }
    setState(() {
      _loading = true;
      _error = null;
    });
    try {
      final offset = loadMore ? _hits.length : 0;
      final response = await widget.book.search(
        query,
        limit: 50,
        offset: offset,
        prefixLast: _prefix,
        sortRelevance: _relevance,
      );
      if (!mounted || query != _controller.text.trim()) {
        return;
      }
      setState(() {
        _response = response;
        if (!loadMore) {
          _hits.clear();
        }
        _hits.addAll(response.hits);
        _loading = false;
      });
    } catch (error) {
      if (!mounted) {
        return;
      }
      setState(() {
        _loading = false;
        _error = error.toString();
      });
    }
  }

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    final scheme = theme.colorScheme;
    final height = MediaQuery.sizeOf(context).height * 0.78;

    return SizedBox(
      height: height,
      child: Padding(
        padding: EdgeInsets.only(
          left: 16,
          right: 16,
          top: 12,
          bottom: MediaQuery.viewInsetsOf(context).bottom + 12,
        ),
        child: Column(
          children: [
            Container(
              width: 40,
              height: 4,
              decoration: BoxDecoration(
                color: scheme.outlineVariant,
                borderRadius: BorderRadius.circular(4),
              ),
            ),
            const SizedBox(height: 14),
            TextField(
              controller: _controller,
              autofocus: true,
              textInputAction: TextInputAction.search,
              onChanged: _onQueryChanged,
              onSubmitted: (_) => _search(),
              decoration: InputDecoration(
                hintText: 'Search in this book',
                prefixIcon: const Icon(Icons.search_rounded),
                suffixIcon: _controller.text.isEmpty
                    ? null
                    : IconButton(
                        tooltip: 'Clear',
                        icon: const Icon(Icons.close_rounded),
                        onPressed: () {
                          _controller.clear();
                          _search();
                        },
                      ),
              ),
            ),
            const SizedBox(height: 10),
            Row(
              children: [
                FilterChip(
                  label: const Text('Prefix'),
                  selected: _prefix,
                  onSelected: (value) {
                    setState(() => _prefix = value);
                    _search();
                  },
                ),
                const SizedBox(width: 8),
                FilterChip(
                  label: const Text('Relevance'),
                  selected: _relevance,
                  onSelected: (value) {
                    setState(() => _relevance = value);
                    _search();
                  },
                ),
                const Spacer(),
                if (_loading)
                  const SizedBox(
                    width: 18,
                    height: 18,
                    child: CircularProgressIndicator(strokeWidth: 2),
                  ),
              ],
            ),
            const SizedBox(height: 8),
            if (_response != null)
              Align(
                alignment: Alignment.centerLeft,
                child: Padding(
                  padding: const EdgeInsets.only(bottom: 6, left: 2),
                  child: Text(
                    '${_response!.totalMatches} ${_response!.totalMatches == 1 ? 'match' : 'matches'}',
                    style: theme.textTheme.bodySmall?.copyWith(
                      color: scheme.onSurfaceVariant,
                    ),
                  ),
                ),
              ),
            Expanded(child: _buildResults(context)),
          ],
        ),
      ),
    );
  }

  Widget _buildResults(BuildContext context) {
    final theme = Theme.of(context);
    final scheme = theme.colorScheme;
    if (_error != null) {
      return Center(
        child: Text(
          _error!,
          textAlign: TextAlign.center,
          style: theme.textTheme.bodyMedium?.copyWith(color: scheme.error),
        ),
      );
    }
    if (_controller.text.trim().isEmpty) {
      return Center(
        child: Text(
          'Type a word or phrase to search the canonical text index.',
          textAlign: TextAlign.center,
          style: theme.textTheme.bodyMedium?.copyWith(
            color: scheme.onSurfaceVariant,
          ),
        ),
      );
    }
    if (_hits.isEmpty && !_loading) {
      return Center(
        child: Text(
          'No matches found.',
          style: theme.textTheme.bodyMedium?.copyWith(
            color: scheme.onSurfaceVariant,
          ),
        ),
      );
    }
    final hasMore = _response?.hasMore ?? false;
    return ListView.separated(
      itemCount: _hits.length + (hasMore ? 1 : 0),
      separatorBuilder: (_, _) => Divider(
        height: 1,
        color: scheme.outlineVariant.withValues(alpha: 0.4),
      ),
      itemBuilder: (context, index) {
        if (index == _hits.length) {
          return Padding(
            padding: const EdgeInsets.symmetric(vertical: 12),
            child: Center(
              child: OutlinedButton(
                onPressed: _loading ? null : () => _search(loadMore: true),
                child: const Text('Load more'),
              ),
            ),
          );
        }
        final hit = _hits[index];
        return ListTile(
          contentPadding: const EdgeInsets.symmetric(horizontal: 4, vertical: 4),
          title: Text(
            hit.snippet,
            maxLines: 3,
            overflow: TextOverflow.ellipsis,
            style: theme.textTheme.bodyMedium?.copyWith(height: 1.4),
          ),
          subtitle: Text(
            '${hit.kindName} · character ${hit.displayStart}',
            style: theme.textTheme.bodySmall?.copyWith(
              color: scheme.onSurfaceVariant,
            ),
          ),
          trailing: const Icon(Icons.chevron_right_rounded),
          onTap: () => Navigator.pop(context, hit),
        );
      },
    );
  }
}
