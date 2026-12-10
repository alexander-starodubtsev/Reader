# Build
```bash
cmake -S . -B build && \
cmake --build build -j$(nproc)
```
Alternatively, run `just --list` to see all available build commands and configuration
options for a more convenient build workflow.

# Dependencies
- CMake \>= 3.15
- C++17 compiler (GCC / Clang / MSVC)
- SQLite3
- PkgConfig
- FFmpeg (`libavformat`, `libavcodec`, `libswresample`, `libavutil`)
- whisper.cpp
- Whisper model: `ggml-tiny.bin`
- sqlite_modern_cpp
