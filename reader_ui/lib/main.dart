import 'package:material_ui/material_ui.dart';

import 'app.dart';
import 'native/native_backend.dart';

void main() {
  WidgetsFlutterBinding.ensureInitialized();
  runApp(ReaderApp(backend: NativeBackend()));
}
