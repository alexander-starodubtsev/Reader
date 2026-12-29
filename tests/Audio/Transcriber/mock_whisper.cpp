#include "mock_whisper.h"

#include <algorithm>
#include <utility>

namespace mock_whisper {

State& state() {
    static State s;
    return s;
}

void State::reset() { *this = State{}; }

// Небольшая таблица: id -> code. Реальный Whisper поддерживает ~99 языков,
// нам для тестов достаточно нескольких.
static const std::vector<std::pair<int, std::string>> kLanguages = {
    {0, "en"}, {1, "ru"}, {2, "de"}, {3, "fr"},  {4, "es"},  {5, "it"},  {6, "pt"},
    {7, "nl"}, {8, "pl"}, {9, "uk"}, {10, "ja"}, {11, "ko"}, {12, "zh"},
};

int langIdFromCode(const std::string& code) {
    for (const auto& [id, c] : kLanguages) {
        if (c == code) {
            return id;
        }
    }
    return -1;
}

std::string langStrFromId(int id) {
    for (const auto& [i, c] : kLanguages) {
        if (i == id) {
            return c;
        }
    }
    return "";
}

} // namespace mock_whisper

// ---------------------------------------------------------------------------
// Мок-реализация C API Whisper.
// Символы совпадают с настоящими, поэтому линкер подставит их вместо
// реальной библиотеки. Реальный libwhisper НЕ линкуется в тестовый бинарник.
// ---------------------------------------------------------------------------
extern "C" {

struct whisper_context_params whisper_context_default_params(void) {
    whisper_context_params p{};
    p.use_gpu = false;
    p.flash_attn = false;
    p.gpu_device = 0;
    return p;
}

struct whisper_full_params whisper_full_default_params(enum whisper_sampling_strategy strategy) {
    whisper_full_params p{};
    p.strategy = strategy;
    // Остальные поля zero-initialized — оболочка всё равно их перезапишет
    // (или они не используются нашим моком).
    return p;
}

struct whisper_context* whisper_init_from_file_with_params(const char* path,
                                                           struct whisper_context_params params) {
    auto& s = mock_whisper::state();
    s.init_calls++;
    s.last_model_path = (path != nullptr) ? path : "";
    s.last_init_use_gpu = params.use_gpu;
    s.last_init_flash_attn = params.flash_attn;
    s.last_init_gpu_device = params.gpu_device;

    if (s.init_should_fail) {
        s.last_init_ctx = nullptr;
        return nullptr;
    }

    static int fake_ctx = 0xDEAD;
    s.last_init_ctx = &fake_ctx;
    return reinterpret_cast<struct whisper_context*>(&fake_ctx);
}

void whisper_free(struct whisper_context* ctx) {
    auto& s = mock_whisper::state();
    s.free_calls++;
    s.last_free_ctx = ctx;
}

int whisper_pcm_to_mel(struct whisper_context* /*ctx*/, const float* /*samples*/, int n_samples,
                       int n_threads) {
    auto& s = mock_whisper::state();
    s.pcm_to_mel_calls++;
    s.last_pcm_to_mel_n_samples = n_samples;
    s.last_pcm_to_mel_threads = n_threads;
    return s.pcm_to_mel_result;
}

int whisper_lang_auto_detect(struct whisper_context* /*ctx*/, int /*offset_ms*/, int /*n_threads*/,
                             float* /*lang_probs*/) {
    auto& s = mock_whisper::state();
    const int callIndex = s.lang_auto_detect_calls++;
    if (!s.lang_auto_detect_sequence.empty()) {
        const size_t index =
            std::min(static_cast<size_t>(callIndex), s.lang_auto_detect_sequence.size() - 1);
        return s.lang_auto_detect_sequence[index];
    }
    return s.lang_auto_detect_id;
}

const char* whisper_lang_str(int id) {
    auto& s = mock_whisper::state();
    if (s.lang_str_returns_null) {
        return nullptr;
    }
    std::string result = mock_whisper::langStrFromId(id);
    if (result.empty()) {
        return nullptr;
    }
    s.lang_str_storage.push_back(std::move(result));
    return s.lang_str_storage.back().c_str();
}

int whisper_lang_id(const char* lang) {
    if (lang == nullptr) {
        return -1;
    }
    return mock_whisper::langIdFromCode(lang);
}

int whisper_full(struct whisper_context* /*ctx*/, struct whisper_full_params params,
                 const float* /*samples*/, int n_samples) {
    auto& s = mock_whisper::state();
    s.full_calls++;

    s.last_full_strategy = params.strategy;
    s.last_full_greedy_best_of = params.greedy.best_of;
    s.last_full_temperature = params.temperature;
    s.last_full_temperature_inc = params.temperature_inc;
    s.last_full_translate = params.translate;
    s.last_full_no_context = params.no_context;
    s.last_full_no_timestamps = params.no_timestamps;
    s.last_full_print_progress = params.print_progress;
    s.last_full_print_realtime = params.print_realtime;
    s.last_full_print_timestamps = params.print_timestamps;
    s.last_full_print_special = params.print_special;
    s.last_full_token_timestamps = params.token_timestamps;
    s.last_full_tdrz_enable = params.tdrz_enable;
    s.last_full_n_threads = params.n_threads;
    s.last_full_detect_language = params.detect_language;
    s.last_full_language = (params.language != nullptr) ? params.language : "";
    s.last_full_n_samples = n_samples;

    return s.full_result;
}

int whisper_full_n_segments(struct whisper_context* /*ctx*/) {
    return static_cast<int>(mock_whisper::state().segments.size());
}

const char* whisper_full_get_segment_text(struct whisper_context* /*ctx*/, int i_segment) {
    auto& s = mock_whisper::state();
    if (i_segment < 0 || i_segment >= static_cast<int>(s.segments.size())) {
        return "";
    }
    s.segment_text_storage.push_back(s.segments[i_segment]);
    return s.segment_text_storage.back().c_str();
}

int64_t whisper_full_get_segment_t0(struct whisper_context* /*ctx*/, int i_segment) {
    const auto& s = mock_whisper::state();
    if (i_segment < 0 || i_segment >= static_cast<int>(s.segment_t0.size())) {
        return 0;
    }
    return s.segment_t0[i_segment];
}

int64_t whisper_full_get_segment_t1(struct whisper_context* /*ctx*/, int i_segment) {
    const auto& s = mock_whisper::state();
    if (i_segment < 0 || i_segment >= static_cast<int>(s.segment_t1.size())) {
        return 0;
    }
    return s.segment_t1[i_segment];
}

int whisper_full_n_tokens(struct whisper_context* /*ctx*/, int i_segment) {
    const auto& s = mock_whisper::state();
    if (i_segment < 0 || i_segment >= static_cast<int>(s.tokens.size())) {
        return 0;
    }
    return static_cast<int>(s.tokens[i_segment].size());
}

const char* whisper_full_get_token_text(struct whisper_context* /*ctx*/, int i_segment,
                                        int i_token) {
    auto& s = mock_whisper::state();
    if (i_segment < 0 || i_segment >= static_cast<int>(s.tokens.size())) {
        return nullptr;
    }
    const auto& tokens = s.tokens[i_segment];
    if (i_token < 0 || i_token >= static_cast<int>(tokens.size())) {
        return nullptr;
    }
    s.token_text_storage.push_back(tokens[i_token].text);
    return s.token_text_storage.back().c_str();
}

whisper_token_data whisper_full_get_token_data(struct whisper_context* /*ctx*/, int i_segment,
                                               int i_token) {
    const auto& s = mock_whisper::state();
    whisper_token_data data{};
    data.p = 1.0F;
    if (i_segment < 0 || i_segment >= static_cast<int>(s.tokens.size())) {
        return data;
    }
    const auto& tokens = s.tokens[i_segment];
    if (i_token < 0 || i_token >= static_cast<int>(tokens.size())) {
        return data;
    }
    data.t0 = tokens[i_token].t0;
    data.t1 = tokens[i_token].t1;
    data.p = tokens[i_token].p;
    return data;
}

} // extern "C"
