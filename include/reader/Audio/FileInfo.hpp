#pragma once

#include <cstdint>
#include <string>

// Метаданные одного аудиофайла книги.
struct FileInfo {
    int64_t     id       = 0;   // первичный ключ в БД
    std::string relPath;        // путь относительно папки книги
    int         index    = 0;   // порядковый номер в книге (natural sort)
    double      duration = 0.0; // длительность в секундах

    // Технические параметры (заполняются при prepare/refresh, Decoder их использует,
    // чтобы не зондировать файл повторно).
    int         sampleRate = 0;
    int         channels   = 0;
    std::string codec;          // "mp3", "aac", "flac", "opus", ...
    int64_t     bitrate    = 0; // бит/с

    // Для проверки актуальности записи (файл перекодировали / заменили).
    int64_t     size       = 0; // байт
    int64_t     mtime      = 0; // unix time

    // Метаданные из тегов, если есть.
    std::string title;
};
