import 'package:material_ui/material_ui.dart';

import '../models.dart';
import '../utils/format.dart' show formatDuration;

/// Persistent bottom playback panel with transport controls and progress.
class PlaybackBar extends StatefulWidget {
  const PlaybackBar({
    super.key,
    required this.playback,
    required this.anchorCount,
    required this.syncBusy,
    this.syncProgress,
    required this.onPlayPause,
    required this.onSeek,
    required this.onStop,
  });

  final PlaybackInfo playback;
  final int anchorCount;
  final bool syncBusy;
  final SyncProgressInfo? syncProgress;
  final VoidCallback onPlayPause;
  final ValueChanged<double> onSeek;
  final VoidCallback onStop;

  @override
  State<PlaybackBar> createState() => _PlaybackBarState();
}

class _PlaybackBarState extends State<PlaybackBar> {
  double? _dragValue;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    final scheme = theme.colorScheme;
    final playback = widget.playback;
    final duration = playback.duration > 0 ? playback.duration : 1.0;
    final position = (playback.position.clamp(0.0, duration)).toDouble();
    final shown = (_dragValue ?? position).clamp(0.0, duration).toDouble();
    final remaining = (playback.duration - shown).clamp(0.0, playback.duration);
    final progress = widget.syncProgress;
    final syncing = widget.syncBusy || (progress?.isWorking ?? false);
    final percent = progress != null && progress.fraction > 0 && progress.fraction < 1
        ? ' ${(progress.fraction * 100).round()}%'
        : '';

    return Material(
      color: scheme.surfaceContainerLow,
      child: SafeArea(
        top: false,
        child: Container(
          decoration: BoxDecoration(
            border: Border(
              top: BorderSide(
                color: scheme.outlineVariant.withValues(alpha: 0.5),
              ),
            ),
          ),
          padding: const EdgeInsets.fromLTRB(16, 6, 16, 10),
          child: Column(
            mainAxisSize: MainAxisSize.min,
            children: [
              if (playback.hasAudio)
                SliderTheme(
                  data: SliderTheme.of(context).copyWith(
                    trackHeight: 3,
                    thumbShape:
                        const RoundSliderThumbShape(enabledThumbRadius: 6),
                    overlayShape:
                        const RoundSliderOverlayShape(overlayRadius: 14),
                  ),
                  child: Slider(
                    value: shown,
                    max: duration,
                    onChanged: (value) => setState(() => _dragValue = value),
                    onChangeEnd: (value) {
                      setState(() => _dragValue = null);
                      widget.onSeek(value);
                    },
                  ),
                ),
              Row(
                children: [
                  IconButton.filledTonal(
                    tooltip: playback.isPlaying ? 'Pause' : 'Play',
                    onPressed: playback.hasAudio ? widget.onPlayPause : null,
                    icon: Icon(
                      playback.isPlaying
                          ? Icons.pause_rounded
                          : Icons.play_arrow_rounded,
                    ),
                  ),
                  const SizedBox(width: 12),
                  Expanded(
                    child: Column(
                      crossAxisAlignment: CrossAxisAlignment.start,
                      mainAxisSize: MainAxisSize.min,
                      children: [
                        if (playback.hasAudio)
                          Text(
                            '${formatDuration(shown)} / ${formatDuration(playback.duration)}',
                            style: theme.textTheme.bodyMedium?.copyWith(
                              fontWeight: FontWeight.w600,
                              fontFeatures: const [FontFeature.tabularFigures()],
                            ),
                          )
                        else
                          Text(
                            'No audio in this book',
                            style: theme.textTheme.bodyMedium?.copyWith(
                              color: scheme.onSurfaceVariant,
                            ),
                          ),
                        const SizedBox(height: 2),
                        Row(
                          children: [
                            if (playback.hasAudio)
                              Text(
                                '${formatDuration(remaining)} left',
                                style: theme.textTheme.bodySmall?.copyWith(
                                  color: scheme.onSurfaceVariant,
                                ),
                              ),
                            if (playback.hasAudio) const SizedBox(width: 10),
                            if (syncing)
                              Row(
                                mainAxisSize: MainAxisSize.min,
                                children: [
                                  SizedBox(
                                    width: 11,
                                    height: 11,
                                    child: CircularProgressIndicator(
                                      strokeWidth: 2,
                                      color: scheme.primary,
                                    ),
                                  ),
                                  const SizedBox(width: 5),
                                  Text(
                                    'Syncing…$percent',
                                    style: theme.textTheme.bodySmall?.copyWith(
                                      color: scheme.primary,
                                    ),
                                  ),
                                ],
                              )
                            else if (progress?.isDegraded ?? false)
                              Text(
                                'Sync needs retry',
                                style: theme.textTheme.bodySmall?.copyWith(
                                  color: scheme.error,
                                ),
                              )
                            else if (widget.anchorCount > 0)
                              Text(
                                '${widget.anchorCount} sync anchors',
                                style: theme.textTheme.bodySmall?.copyWith(
                                  color: scheme.onSurfaceVariant,
                                ),
                              )
                            else if (progress?.isComplete ?? false)
                              Text(
                                'Sync complete',
                                style: theme.textTheme.bodySmall?.copyWith(
                                  color: scheme.onSurfaceVariant,
                                ),
                              ),
                          ],
                        ),
                      ],
                    ),
                  ),
                  if (playback.hasAudio)
                    IconButton(
                      tooltip: 'Stop',
                      onPressed: widget.onStop,
                      icon: const Icon(Icons.stop_rounded),
                    ),
                ],
              ),
            ],
          ),
        ),
      ),
    );
  }
}
