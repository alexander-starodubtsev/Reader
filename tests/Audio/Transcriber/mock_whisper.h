#pragma once

#include "whisper.h" // только для типов (declarations), не для реализации

#include <deque>
#include <string>
#include <vector>

namespace mock_whisper {

/// A token returned by whisper_full_get_token_text()/get_token_data().
struct MockToken {
    std::string text;
    int64_t t0 = 0; // centiseconds
    int64_t t1 = 0; // centiseconds
    float p = 1.0F;
};

/// Глобальное состояние мока. Тесты настраивают его перед вызовом
/// AudioTranscriber и проверяют записанные вызовы после.
struct State {
    // ---------- Управление поведением ----------
    bool init_should_fail = false; // whisper_init_from_file_with_params -> nullptr
    int pcm_to_mel_result = 0;     // 0 = успех, !=0 = ошибка
    int lang_auto_detect_id = 0;   // id языка, который "определит" Whisper (0 = "en")
    /// Optional per-call sequence for language detection (overrides id).
    std::vector<int> lang_auto_detect_sequence;
    bool lang_str_returns_null = false; // whisper_lang_str -> nullptr
    int full_result = 0;                // 0 = успех, !=0 = ошибка
    std::vector<std::string> segments;  // тексты сегментов, возвращаемые whisper_full_*
    /// Optional segment timestamps in centiseconds (indexed by segment).
    std::vector<int64_t> segment_t0;
    std::vector<int64_t> segment_t1;
    /// Optional per-segment token lists (indexed by segment then token).
    std::vector<std::vector<MockToken>> tokens;

    // ---------- Запись вызовов ----------
    int init_calls = 0;
    std::string last_model_path;
    void* last_init_ctx = nullptr;
    void* last_free_ctx = nullptr;
    int free_calls = 0;
    int pcm_to_mel_calls = 0;
    int last_pcm_to_mel_n_samples = 0;
    int last_pcm_to_mel_threads = 0;
    int lang_auto_detect_calls = 0;
    int full_calls = 0;
    int last_full_n_samples = 0;

    // ---------- whisper_context_params ----------
    bool last_init_use_gpu = false;
    bool last_init_flash_attn = false;
    int last_init_gpu_device = -1;

    // ---------- whisper_full_params ----------
    whisper_sampling_strategy last_full_strategy = WHISPER_SAMPLING_GREEDY;
    int last_full_greedy_best_of = 0;
    float last_full_temperature = -1.0F;
    float last_full_temperature_inc = -1.0F;
    bool last_full_translate = true;
    bool last_full_no_context = false;
    bool last_full_no_timestamps = false;
    bool last_full_print_progress = true;
    bool last_full_print_realtime = true;
    bool last_full_print_timestamps = true;
    bool last_full_print_special = true;
    bool last_full_token_timestamps = true;
    bool last_full_tdrz_enable = true;
    int last_full_n_threads = 0;
    std::string last_full_language;
    bool last_full_detect_language = true;

    // ---------- Хранилище возвращаемых строк (чтобы c_str() жил) ----------
    std::deque<std::string> lang_str_storage;
    std::deque<std::string> segment_text_storage;
    std::deque<std::string> token_text_storage;

    void reset();
};

State& state();

/// Вспомогательные функции для таблицы языков мока.
int langIdFromCode(const std::string& code); // -1 если неизвестен
std::string langStrFromId(int id);           // "" если неизвестен

} // namespace mock_whisper
