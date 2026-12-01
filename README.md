# Build
```bash
cmake -S . -B build && \
cmake --build build -j$(nproc) && \
./build/AudioBookTranscriber
```

# Dependencies
- CMake \>= 3.15
- C++17 compiler (GCC / Clang / MSVC)
- SQLite3
- PkgConfig
- FFmpeg (`libavformat`, `libavcodec`, `libswresample`, `libavutil`)
- whisper.cpp
- Whisper model: `ggml-tiny.bin`
