/// Formats seconds as `m:ss` or `h:mm:ss`.
String formatDuration(double seconds) {
  if (!seconds.isFinite || seconds <= 0) {
    return '0:00';
  }
  final total = seconds.floor();
  final hours = total ~/ 3600;
  final minutes = (total % 3600) ~/ 60;
  final secs = total % 60;
  String two(int value) => value.toString().padLeft(2, '0');
  if (hours > 0) {
    return '$hours:${two(minutes)}:${two(secs)}';
  }
  return '$minutes:${two(secs)}';
}
