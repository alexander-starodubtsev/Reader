import 'package:file_picker/file_picker.dart';

/// Opens a native directory chooser and returns the selected path, or null.
typedef DirectoryPicker = Future<String?> Function({String? dialogTitle});

/// Opens a native file chooser filtered to [allowedExtensions].
typedef BookFilePicker = Future<String?> Function({
  String? dialogTitle,
  List<String>? allowedExtensions,
});

/// Default directory picker backed by `file_picker`.
Future<String?> pickDirectory({String? dialogTitle}) async {
  final uri = await FilePicker.pickDirectory(dialogTitle: dialogTitle);
  if (uri == null) {
    return null;
  }
  if (uri.isScheme('file')) {
    return uri.toFilePath();
  }
  return uri.toString();
}

/// Default book file picker backed by `file_picker`.
Future<String?> pickBookFile({
  String? dialogTitle,
  List<String>? allowedExtensions,
}) async {
  final file = await FilePicker.pickFile(
    dialogTitle: dialogTitle,
    type: FileType.custom,
    allowedExtensions: allowedExtensions,
  );
  return file?.path;
}
