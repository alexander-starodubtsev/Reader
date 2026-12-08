#pragma once

#include "FileInfo.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// База метаданных аудиокниги.
// Хранится в <bookDir>/.book_cache/meta.db (SQLite).
//
// Жизненный цикл:
//   1) Конструктор — запоминает путь, ничего не делает.
//   2) prepare()   — открывает/создаёт БД, сканирует папку при первом запуске,
//                    синхронизирует изменения (добавленные/пропавшие/изменённые файлы).
//   3) Любые методы чтения/записи.
//
// Все методы, которые могут упасть (I/O, SQLite, FFmpeg-зондирование),
// бросают std::runtime_error с контекстом в сообщении.
//
// Потокобезопасность: внутри std::mutex на каждый публичный метод;
// несколько Decoder'ов могут одновременно обращаться к одному экземпляру.
class AudioFilesBase {
public:
    // Ключи для savePosition/loadPosition, чтобы не путать прогресс
    // прослушивания и прогресс транскрипции.
    static constexpr const char* kKeyListen     = "listen";
    static constexpr const char* kKeyTranscribe = "transcribe";

    explicit AudioFilesBase(std::string bookDir);
    ~AudioFilesBase();

    AudioFilesBase(const AudioFilesBase&)            = delete;
    AudioFilesBase& operator=(const AudioFilesBase&) = delete;
    AudioFilesBase(AudioFilesBase&&) noexcept;
    AudioFilesBase& operator=(AudioFilesBase&&) noexcept;

    // Открыть или создать .book_cache/meta.db и синхронизировать с диском.
    // Идемпотентен. Бросает исключение при ошибке.
    void prepare();

    // Принудительная пересинхронизация с диском (prepare() вызывает его неявно).
    // Возвращает true, если что-то изменилось (появились/пропали/обновились файлы).
    bool refresh();

    // true, если хотя бы один файл на диске новее/другого размера,
    // либо пропал, либо появился новый. Не модифицирует БД.
    bool isStale() const;

    // ---- Чтение метаданных ----
    int  fileCount() const;
    FileInfo getFile(int index) const;              // index — порядковый номер в книге
    std::vector<FileInfo> allFiles() const;

    // Суммарная длительность всех файлов книги, в секундах.
    // Удобно для прогресс-бара (pos / totalSeconds).
    double totalSeconds() const;

    // Суммарная длительность файлов [0, index). Т.е. абсолютная позиция
    // начала файла index от начала книги.
    double absoluteStartTime(int index) const;

    // Преобразование абсолютной позиции (от начала книги) в пару
    // {индекс файла, смещение внутри файла в секундах}.
    // Клампится в [0, totalSeconds()].
    std::pair<int, double> locateByTime(double absSeconds) const;

    // ---- Сохранение прогресса ----
    // key — см. kKeyListen / kKeyTranscribe.
    void   savePosition(const std::string& key, double seconds);
    double loadPosition(const std::string& key) const;   // 0.0, если записи нет

    // ---- Метаданные книги (title/author/cover и т.п.) ----
    std::string bookMeta(const std::string& key) const;            // "" если нет
    void        setBookMeta(const std::string& key,
                            const std::string& value);

    // ---- Служебное ----
    const std::string& bookDir()  const;   // абсолютный путь к папке книги
    const std::string& cacheDir() const;   // <bookDir>/.book_cache

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
