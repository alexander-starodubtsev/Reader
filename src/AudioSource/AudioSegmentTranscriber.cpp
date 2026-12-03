#include "reader/audio/AudioSegmentTranscriber.hpp"
#include "reader/audio/AudioCache.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <stdexcept>
#include <vector>

namespace {

std::vector<float> loadBinaryCacheSegment(const std::filesystem::path& cachePath,
                                          int64_t startSample, int64_t durationSamples) {
    std::ifstream file(cachePath, std::ios::binary | std::ios::ate);
    if (!file) {
        throw std::runtime_error("Failed to read binary cache file: " + cachePath.string());
    }

    auto fileSize = file.tellg();
    int64_t totalSamples = static_cast<int64_t>(fileSize) / static_cast<int64_t>(sizeof(float));

    std::vector<float> out(static_cast<size_t>(durationSamples), 0.0f);

    if (startSample >= totalSamples || durationSamples <= 0) {
        return out;
    }

    int64_t validSamples = std::min(durationSamples, totalSamples - startSample);
    if (validSamples > 0) {
        file.seekg(startSample * static_cast<int64_t>(sizeof(float)), std::ios::beg);
        file.read(reinterpret_cast<char*>(out.data()),
                  validSamples * static_cast<int64_t>(sizeof(float)));
    }

    return out;
}

} // namespace

AudioSegmentTranscriber::AudioSegmentTranscriber(const std::string& directoryPath,
                                                 AudioTranscriber& transcriber,
                                                 AudioLibraryDatabase& database)
    : directoryPath_(directoryPath),
      absBookPath_(std::filesystem::absolute(directoryPath_).string()), transcriber_(transcriber),
      database_(database) {}

TranscribeResult AudioSegmentTranscriber::transcribe(double startSeconds, double durationSeconds) {
    if (!std::isfinite(startSeconds) || !std::isfinite(durationSeconds)) {
        throw std::invalid_argument("Start seconds and duration seconds must be finite numbers.");
    }
    if (startSeconds < 0.0) {
        throw std::out_of_range("Start seconds cannot be negative.");
    }
    if (durationSeconds <= 0.0) {
        throw std::out_of_range("Duration seconds must be strictly positive.");
    }

    TranscribeResult result;

    // 1. Проверяем актуальное состояние книги в БД
    auto bookOpt = database_.findBook(absBookPath_);
    if (!bookOpt) {
        result.status = TranscribeStatus::BookNotFound;
        return result;
    }

    const BookRecord& book = *bookOpt;
    auto allFiles = database_.getFilesForBook(book.id);

    // Определяем, завершено ли декодирование всей книги
    bool allDecoded = !allFiles.empty();
    for (const auto& f : allFiles) {
        if (!f.isDecoded) {
            allDecoded = false;
            break;
        }
    }

    result.decodedSeconds = reader::audio::samplesToSeconds(book.totalDurationSamples);
    result.bookFullyDecoded = allDecoded;

    int64_t startSample = static_cast<int64_t>(
        std::round(startSeconds * static_cast<double>(reader::audio::kSampleRate)));
    int64_t requestedDurationSamples = static_cast<int64_t>(
        std::round(durationSeconds * static_cast<double>(reader::audio::kSampleRate)));
    int64_t endSample = startSample + requestedDurationSamples;

    if (endSample < startSample) {
        result.status = TranscribeStatus::OutOfBounds;
        return result;
    }

    // 2. Проверяем границы: если запрашиваемый конец выходит за пределы уже декодированных сэмплов
    if (endSample > book.totalDurationSamples) {
        if (allDecoded) {
            // Книга декодирована целиком — запрос действительно выходит за конец аудиокниги
            result.status = TranscribeStatus::OutOfBounds;
        } else {
            // Книга еще в процессе декодирования — нужный участок просто не дошел до очереди
            result.status = TranscribeStatus::NotDecoded;
        }
        return result;
    }

    // 3. Получаем все файлы, пересекающие [startSample, endSample), отсортированные по file_order
    auto intersectingFiles = database_.findFilesIntersecting(book.id, startSample, endSample);
    if (intersectingFiles.empty()) {
        result.status = allDecoded ? TranscribeStatus::OutOfBounds : TranscribeStatus::NotDecoded;
        return result;
    }

    // Дополнительная страховка: убеждаемся, что все затронутые файлы помечены как декодированные
    // и их таймлайн непрерывен (на случай, если параллельно был вызван prepare() после изменения файлов)
    int64_t expectedStart = intersectingFiles.front().startSample;
    for (const auto& file : intersectingFiles) {
        if (!file.isDecoded || file.startSample != expectedStart) {
            result.status = TranscribeStatus::NotDecoded;
            return result;
        }
        expectedStart = file.endSample;
    }

    // 4. Собираем сэмплы из одного или нескольких последовательных кэш-файлов
    std::vector<float> combinedSamples;
    combinedSamples.reserve(static_cast<size_t>(requestedDurationSamples));

    for (const auto& file : intersectingFiles) {
        int64_t fragStart = std::max(startSample, file.startSample);
        int64_t fragEnd = std::min(endSample, file.endSample);

        int64_t localStartSample = fragStart - file.startSample;
        int64_t localDurationSamples = fragEnd - fragStart;

        std::filesystem::path cacheFilePath =
            reader::audio::getCacheFilePath(directoryPath_, file.path);

        if (!std::filesystem::exists(cacheFilePath)) {
            result.status = TranscribeStatus::NotDecoded;
            return result;
        }

        auto fileSamples =
            loadBinaryCacheSegment(cacheFilePath, localStartSample, localDurationSamples);
        combinedSamples.insert(combinedSamples.end(), fileSamples.begin(), fileSamples.end());
    }

    // 5. Передаем склеенный буфер в Whisper
    result.text = transcriber_.transcribeSamples(combinedSamples);
    result.status = TranscribeStatus::Success;
    return result;
}