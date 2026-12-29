import 'package:material_ui/material_ui.dart';

import 'backend.dart';
import 'directory_picker.dart';
import 'screens/library_screen.dart';

/// Root Flutter application; the backend is injected so tests can use a fake.
class ReaderApp extends StatelessWidget {
  const ReaderApp({
    super.key,
    required this.backend,
    this.pickDirectoryFn,
    this.pickFileFn,
  });

  final ReaderBackend backend;
  final DirectoryPicker? pickDirectoryFn;
  final BookFilePicker? pickFileFn;

  @override
  Widget build(BuildContext context) {
    return MaterialApp(
      title: 'Reader',
      debugShowCheckedModeBanner: false,
      themeMode: ThemeMode.system,
      theme: _buildTheme(Brightness.light),
      darkTheme: _buildTheme(Brightness.dark),
      home: LibraryScreen(
        backend: backend,
        pickDirectoryFn: pickDirectoryFn ?? pickDirectory,
        pickFileFn: pickFileFn ?? pickBookFile,
      ),
    );
  }
}

ThemeData _buildTheme(Brightness brightness) {
  final isDark = brightness == Brightness.dark;
  final scheme = ColorScheme.fromSeed(
    seedColor: isDark ? const Color(0xFF9DB8E8) : const Color(0xFF365B8C),
    brightness: brightness,
  );
  final base = ThemeData(
    colorScheme: scheme,
    brightness: brightness,
    useMaterial3: true,
  );
  return base.copyWith(
    scaffoldBackgroundColor:
        isDark ? const Color(0xFF12151B) : const Color(0xFFF7F8FA),
    appBarTheme: AppBarTheme(
      backgroundColor:
          isDark ? const Color(0xFF12151B) : const Color(0xFFF7F8FA),
      surfaceTintColor: Colors.transparent,
      elevation: 0,
      scrolledUnderElevation: 0,
      centerTitle: false,
      titleTextStyle: base.textTheme.titleLarge?.copyWith(
        fontWeight: FontWeight.w700,
        color: scheme.onSurface,
      ),
    ),
    inputDecorationTheme: InputDecorationTheme(
      filled: true,
      fillColor: scheme.surfaceContainerHighest.withValues(alpha: 0.55),
      contentPadding: const EdgeInsets.symmetric(horizontal: 16, vertical: 14),
      border: OutlineInputBorder(
        borderRadius: BorderRadius.circular(14),
        borderSide: BorderSide.none,
      ),
      enabledBorder: OutlineInputBorder(
        borderRadius: BorderRadius.circular(14),
        borderSide: BorderSide.none,
      ),
      focusedBorder: OutlineInputBorder(
        borderRadius: BorderRadius.circular(14),
        borderSide: BorderSide(color: scheme.primary, width: 1.5),
      ),
    ),
    filledButtonTheme: FilledButtonThemeData(
      style: FilledButton.styleFrom(
        padding: const EdgeInsets.symmetric(horizontal: 20, vertical: 14),
        shape: RoundedRectangleBorder(borderRadius: BorderRadius.circular(14)),
      ),
    ),
    snackBarTheme: SnackBarThemeData(
      behavior: SnackBarBehavior.floating,
      shape: RoundedRectangleBorder(borderRadius: BorderRadius.circular(12)),
    ),
  );
}
