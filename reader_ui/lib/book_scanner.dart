import 'dart:io';

/// Audio file extensions understood by the C++ audio scanner.
const Set<String> kBookAudioExtensions = {
  'mp3',
  'm4a',
  'm4b',
  'aac',
  'flac',
  'ogg',
  'opus',
  'wav',
  'wma',
  'ape',
  'aiff',
  'aif',
  'alac',
  'mka',
  'wv',
  'tta',
  'dsf',
  'dff',
  'mp2',
  'mpga',
  'mp4',
};

/// Text formats understood by the text importer.
const Set<String> kBookTextExtensions = {'txt', 'fb2', 'epub'};

String _extension(String path) {
  final name = path.replaceAll('\\', '/').split('/').last;
  final dot = name.lastIndexOf('.');
  if (dot <= 0 || dot == name.length - 1) {
    return '';
  }
  return name.substring(dot + 1).toLowerCase();
}

String _basename(String path) {
  final normalized = path.replaceAll('\\', '/');
  final trimmed = normalized.endsWith('/')
      ? normalized.substring(0, normalized.length - 1)
      : normalized;
  final slash = trimmed.lastIndexOf('/');
  return slash >= 0 ? trimmed.substring(slash + 1) : trimmed;
}

/// Returns the last path component, handling both `/` and `\` separators.
String bookFolderName(String path) => _basename(path);

/// Whether [path] looks like a supported audio file.
bool isSupportedAudioFile(String path) =>
    kBookAudioExtensions.contains(_extension(path));

/// Whether [path] looks like a supported text book file.
bool isSupportedTextFile(String path) =>
    kBookTextExtensions.contains(_extension(path));

/// Whether [path] is an audio or text file the reader can open.
bool isSupportedBookFile(String path) =>
    isSupportedAudioFile(path) || isSupportedTextFile(path);

bool _containsAudio(Directory directory, {required int depth}) {
  if (depth > 32) {
    return false;
  }
  List<FileSystemEntity> entries;
  try {
    entries = directory.listSync(followLinks: false);
  } on FileSystemException {
    return false;
  }
  for (final entry in entries) {
    final name = _basename(entry.path);
    if (name.startsWith('.')) {
      continue;
    }
    if (entry is File) {
      if (isSupportedAudioFile(entry.path)) {
        return true;
      }
    } else if (entry is Directory) {
      if (_containsAudio(entry, depth: depth + 1)) {
        return true;
      }
    }
  }
  return false;
}

/// Whether [directoryPath] contains audio files, including chapter subfolders.
bool hasAudioFiles(String directoryPath) {
  final directory = Directory(directoryPath);
  try {
    if (!directory.existsSync()) {
      return false;
    }
  } on FileSystemException {
    return false;
  }
  return _containsAudio(directory, depth: 0);
}

/// Whether [directoryPath] directly contains audio files (not in subfolders).
bool hasDirectAudioFiles(String directoryPath) {
  final directory = Directory(directoryPath);
  try {
    if (!directory.existsSync()) {
      return false;
    }
    return directory
        .listSync(followLinks: false)
        .whereType<File>()
        .any((file) => isSupportedAudioFile(file.path));
  } on FileSystemException {
    return false;
  }
}

void _collectTextBooks(
  Directory directory,
  List<String> output, {
  required int depth,
}) {
  if (depth > 32) {
    return;
  }
  List<FileSystemEntity> entries;
  try {
    entries = directory.listSync(followLinks: false);
  } on FileSystemException {
    return;
  }
  for (final entry in entries) {
    final name = _basename(entry.path);
    if (name.startsWith('.') || name == '.book_cache') {
      continue;
    }
    if (entry is File) {
      if (isSupportedTextFile(entry.path)) {
        output.add(entry.path);
      }
    } else if (entry is Directory) {
      _collectTextBooks(entry, output, depth: depth + 1);
    }
  }
}

/// Finds text book files from a file or folder.
///
/// A supported text file resolves to itself. A folder is searched recursively
/// and every supported text file inside it is returned, sorted by path.
List<String> findTextBooks(String path) {
  final type = FileSystemEntity.typeSync(path, followLinks: true);
  if (type == FileSystemEntityType.file) {
    return isSupportedTextFile(path) ? [path] : const [];
  }
  if (type != FileSystemEntityType.directory) {
    return const [];
  }
  final output = <String>[];
  _collectTextBooks(Directory(path), output, depth: 0);
  output.sort((a, b) => a.toLowerCase().compareTo(b.toLowerCase()));
  return output;
}

/// Finds audiobook folders inside [parentDirectory].
///
/// Audiobook collections use a strict one-level structure: each immediate,
/// non-hidden subfolder is either one audiobook (optionally containing chapter
/// subfolders with audio) or ignored. Results are sorted by folder name.
List<String> findAudioBooksInFolder(String parentDirectory) {
  final parent = Directory(parentDirectory);
  List<FileSystemEntity> entries;
  try {
    if (!parent.existsSync()) {
      return const [];
    }
    entries = parent.listSync(followLinks: false);
  } on FileSystemException {
    return const [];
  }

  final folders = <String>[];
  for (final entry in entries) {
    if (entry is! Directory) {
      continue;
    }
    final name = _basename(entry.path);
    if (name.isEmpty || name.startsWith('.') || name == '.book_cache') {
      continue;
    }
    if (_containsAudio(entry, depth: 1)) {
      folders.add(entry.path);
    }
  }
  folders.sort(
    (a, b) => _basename(a).toLowerCase().compareTo(_basename(b).toLowerCase()),
  );
  return folders;
}
