#pragma once

#include "AudioTarget.hpp"

#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

class AudioFilesBase;

// Потоковый декодер аудиокниги.
//
// Работает поверх AudioFilesBase: берёт оттуда порядок файлов и метаданные,
// декодирует через FFmpeg, ресемплит в единый целевой формат.
//
// Позиционирование:
//   * Внутренняя позиция — абсолютная (секунды от начала книги),
//     getPosition() её и возвращает.
//   * jump_forward/jump_back/seekTo переходят внутри одного или нескольких
//     файлов, БЕЗ декодирования «лишнего» аудио.
//   * exact = true  — точный seek: после av_seek_frame доводим до нужного
//                     сэмпла, выбрасывая кадры. Ошибка позиции — 0,
//                     но нужно прочитать до ~50 мс аудио (это <1 мс CPU).
//   * exact = false — быстрый seek по ближайшему keyframe.
//                     Точность ~20–60 мс, скорость чуть выше.
//
// Декодер НЕ потокобезопасен. Один экземпляр — один поток.
// Но несколько Decoder'ов на одном AudioFilesBase — можно (мьютекс в БД).
//
// Все операции, которые могут упасть (I/O, FFmpeg, повреждённый файл),
// бросают std::runtime_error с контекстом (путь, операция, код FFmpeg).
class Decoder {
public:
    // bd должен быть уже подготовлен (prepare() вызван).
    // Ссылка на bd должна жить дольше Decoder.
    Decoder(AudioFilesBase& bd, AudioTarget target = AudioTarget::whisper());
    ~Decoder();

    Decoder(const Decoder&)            = delete;
    Decoder& operator=(const Decoder&) = delete;
    Decoder(Decoder&&) noexcept;
    Decoder& operator=(Decoder&&) noexcept;

    // ---- Декодирование ----

    // Декодировать следующие `seconds` секунд, вернуть сэмплы в целевом
    // формате (float32, interleaved). Длина = seconds * sampleRate * channels,
    // в конце книги — короче. После finished() возвращает пустой вектор.
    std::vector<float> decodeNext(double seconds);

    // ---- Позиционирование ----
    // Возвращаемых сэмплов нет — можно не декодировать «путь» до цели.

    void jump_forward(double seconds, bool exact = true);
    void jump_back   (double seconds, bool exact = true);
    void seekTo      (double absSeconds, bool exact = true);
    void reset();    // в самое начало

    // ---- Состояние ----
    bool   finished()    const;   // позиция >= totalTime()
    double getPosition() const;   // абсолютная, секунды от начала книги
    double totalTime()   const;   // == bd.totalSeconds(), кэшируется

    // Текущий файл и смещение в нём, секунды.
    std::pair<int, double> currentFilePos() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
