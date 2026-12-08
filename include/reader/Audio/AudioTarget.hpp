#pragma once

#include <cstdint>

// Целевой формат, в который Decoder пересемплирует все файлы книги.
// Благодаря единому формату вызывающий код не думает о том, что у файлов
// в книге могут быть разные sample rate / channels / sample format.
struct AudioTarget {
    enum class SampleFormat : uint8_t {
        F32,   // float32, нормализованный [-1.0, 1.0]  — родной для whisper.cpp
        S16    // int16                                  — если понадобится для плеера
    };

    int sampleRate  = 16000;
    int channels    = 1;
    SampleFormat format = SampleFormat::F32;

    // 16000 Hz, mono, F32 — ровно то, что ждёт whisper_full().
    static AudioTarget whisper()  { return {16000, 1, SampleFormat::F32}; }

    // 48000 Hz, stereo, F32 — универсальный формат для аудио-бэкендов.
    static AudioTarget playback() { return {48000, 2, SampleFormat::F32}; }
};
