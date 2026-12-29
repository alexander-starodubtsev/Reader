#include <gtest/gtest.h>

#include "mock_whisper.h"
#include "reader/Audio/AudioTranscriber.hpp"

#include <memory>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

// ---------------------------------------------------------------------------
// Компиляционные проверки: копирование должно быть запрещено.
// ---------------------------------------------------------------------------
static_assert(!std::is_copy_constructible_v<AudioTranscriber>,
              "AudioTranscriber must not be copy-constructible");
static_assert(!std::is_copy_assignable_v<AudioTranscriber>,
              "AudioTranscriber must not be copy-assignable");
static_assert(!std::is_move_constructible_v<AudioTranscriber>,
              "AudioTranscriber must not be move-constructible (user-declared dtor)");
static_assert(!std::is_move_assignable_v<AudioTranscriber>,
              "AudioTranscriber must not be move-assignable");

// ---------------------------------------------------------------------------
// Фикстура: сбрасывает состояние мока перед каждым тестом.
// ---------------------------------------------------------------------------
class AudioTranscriberTest : public ::testing::Test {
  protected:
    void SetUp() override { mock_whisper::state().reset(); }
};

// ===========================================================================
// Конструктор / деструктор
// ===========================================================================

TEST_F(AudioTranscriberTest, ConstructorSuccessPassesModelPathToWhisper) {
    AudioTranscriber at("/models/ggml-base.bin");
    EXPECT_EQ(mock_whisper::state().init_calls, 1);
    EXPECT_EQ(mock_whisper::state().last_model_path, "/models/ggml-base.bin");
}

TEST_F(AudioTranscriberTest, ConstructorConfiguresContextParams) {
    AudioTranscriber at("/models/ggml-base.bin");
    EXPECT_TRUE(mock_whisper::state().last_init_use_gpu);
    EXPECT_TRUE(mock_whisper::state().last_init_flash_attn);
    EXPECT_EQ(mock_whisper::state().last_init_gpu_device, 0);
}

TEST_F(AudioTranscriberTest, ConstructorThrowsWhenWhisperInitFails) {
    mock_whisper::state().init_should_fail = true;
    EXPECT_THROW(AudioTranscriber("/bad/path"), std::runtime_error);
    EXPECT_EQ(mock_whisper::state().init_calls, 1);
    // На неудачной инициализации whisper_free вызываться не должен.
    EXPECT_EQ(mock_whisper::state().free_calls, 0);
}

TEST_F(AudioTranscriberTest, DestructorCallsWhisperFreeWithSameContext) {
    {
        AudioTranscriber at("/models/ggml-base.bin");
    }
    EXPECT_EQ(mock_whisper::state().free_calls, 1);
    EXPECT_EQ(mock_whisper::state().last_free_ctx, mock_whisper::state().last_init_ctx);
    EXPECT_NE(mock_whisper::state().last_init_ctx, nullptr);
}

// ===========================================================================
// getLanguage / changeLanguage
// ===========================================================================

TEST_F(AudioTranscriberTest, InitialLanguageIsEmpty) {
    AudioTranscriber at("/m.bin");
    EXPECT_EQ(at.getLanguage(), "");
}

TEST_F(AudioTranscriberTest, ChangeLanguageSetsCode) {
    AudioTranscriber at("/m.bin");
    at.changeLanguage("en");
    EXPECT_EQ(at.getLanguage(), "en");
}

TEST_F(AudioTranscriberTest, ChangeLanguageNormalizesToLowercase) {
    AudioTranscriber at("/m.bin");
    at.changeLanguage("RU");
    EXPECT_EQ(at.getLanguage(), "ru");
}

TEST_F(AudioTranscriberTest, ChangeLanguageMixedCase) {
    AudioTranscriber at("/m.bin");
    at.changeLanguage("De");
    EXPECT_EQ(at.getLanguage(), "de");
}

TEST_F(AudioTranscriberTest, ChangeLanguageEmptyResetsAutoDetection) {
    AudioTranscriber at("/m.bin");
    at.changeLanguage("en");
    EXPECT_EQ(at.getLanguage(), "en");
    at.changeLanguage("");
    EXPECT_EQ(at.getLanguage(), "");
}

TEST_F(AudioTranscriberTest, ChangeLanguageUnknownThrowsAndKeepsState) {
    AudioTranscriber at("/m.bin");
    EXPECT_THROW(at.changeLanguage("xx"), std::invalid_argument);
    EXPECT_EQ(at.getLanguage(), "");
}

TEST_F(AudioTranscriberTest, ChangeLanguageUnknownAfterValidKeepsPrevious) {
    AudioTranscriber at("/m.bin");
    at.changeLanguage("en");
    EXPECT_THROW(at.changeLanguage("xx"), std::invalid_argument);
    EXPECT_EQ(at.getLanguage(), "en");
}

TEST_F(AudioTranscriberTest, ChangeLanguageWhitespaceOnlyThrows) {
    AudioTranscriber at("/m.bin");
    EXPECT_THROW(at.changeLanguage("   "), std::invalid_argument);
    EXPECT_EQ(at.getLanguage(), "");
}

TEST_F(AudioTranscriberTest, ChangeLanguageWithSurroundingSpacesThrows) {
    AudioTranscriber at("/m.bin");
    EXPECT_THROW(at.changeLanguage(" ru"), std::invalid_argument);
    EXPECT_EQ(at.getLanguage(), "");
}

// ===========================================================================
// transcribeSamples — пустой ввод
// ===========================================================================

TEST_F(AudioTranscriberTest, EmptySamplesReturnsEmptyWithoutCallingWhisper) {
    AudioTranscriber at("/m.bin");
    EXPECT_EQ(at.transcribeSamples({}), "");
    EXPECT_EQ(mock_whisper::state().pcm_to_mel_calls, 0);
    EXPECT_EQ(mock_whisper::state().lang_auto_detect_calls, 0);
    EXPECT_EQ(mock_whisper::state().full_calls, 0);
}

TEST_F(AudioTranscriberTest, EmptySamplesWithManualLanguageReturnsEmpty) {
    AudioTranscriber at("/m.bin");
    at.changeLanguage("en");
    EXPECT_EQ(at.transcribeSamples({}), "");
    EXPECT_EQ(mock_whisper::state().full_calls, 0);
}

// ===========================================================================
// transcribeSamples — автоопределение и кеширование языка
// ===========================================================================

TEST_F(AudioTranscriberTest, FirstCallAutoDetectsAndCachesLanguage) {
    mock_whisper::state().lang_auto_detect_id = 1; // "ru"
    mock_whisper::state().segments = {"Привет"};

    AudioTranscriber at("/m.bin");
    EXPECT_EQ(at.transcribeSamples({0.1F, 0.2F}), "Привет");

    EXPECT_EQ(mock_whisper::state().pcm_to_mel_calls, 1);
    EXPECT_EQ(mock_whisper::state().lang_auto_detect_calls, 1);
    EXPECT_EQ(mock_whisper::state().full_calls, 1);
    EXPECT_EQ(at.getLanguage(), "ru");
    EXPECT_EQ(mock_whisper::state().last_full_language, "ru");
    EXPECT_FALSE(mock_whisper::state().last_full_detect_language);
}

TEST_F(AudioTranscriberTest, SubsequentCallsReuseCachedLanguage) {
    mock_whisper::state().lang_auto_detect_id = 0; // "en"
    mock_whisper::state().segments = {"hi"};

    AudioTranscriber at("/m.bin");
    at.transcribeSamples({0.1F});
    at.transcribeSamples({0.2F});
    at.transcribeSamples({0.3F});

    // Детекция должна произойти ровно один раз.
    EXPECT_EQ(mock_whisper::state().pcm_to_mel_calls, 1);
    EXPECT_EQ(mock_whisper::state().lang_auto_detect_calls, 1);
    EXPECT_EQ(mock_whisper::state().full_calls, 3);
    EXPECT_EQ(mock_whisper::state().last_full_language, "en");
}

TEST_F(AudioTranscriberTest, ManualLanguageSkipsAutoDetection) {
    mock_whisper::state().segments = {"hallo"};

    AudioTranscriber at("/m.bin");
    at.changeLanguage("de");
    EXPECT_EQ(at.transcribeSamples({0.1F}), "hallo");

    EXPECT_EQ(mock_whisper::state().pcm_to_mel_calls, 0);
    EXPECT_EQ(mock_whisper::state().lang_auto_detect_calls, 0);
    EXPECT_EQ(mock_whisper::state().last_full_language, "de");
}

TEST_F(AudioTranscriberTest, ResetLanguageReTriggersAutoDetection) {
    mock_whisper::state().lang_auto_detect_id = 0; // "en"
    mock_whisper::state().segments = {"hi"};

    AudioTranscriber at("/m.bin");
    at.changeLanguage("de");
    at.transcribeSamples({0.1F});
    EXPECT_EQ(mock_whisper::state().lang_auto_detect_calls, 0);

    at.changeLanguage("");
    at.transcribeSamples({0.2F});

    EXPECT_EQ(mock_whisper::state().lang_auto_detect_calls, 1);
    EXPECT_EQ(at.getLanguage(), "en");
    EXPECT_EQ(mock_whisper::state().last_full_language, "en");
}

// ===========================================================================
// transcribeSamples — ошибки
// ===========================================================================

TEST_F(AudioTranscriberTest, MelComputationFailureThrowsAndSkipsFull) {
    mock_whisper::state().pcm_to_mel_result = -1;

    AudioTranscriber at("/m.bin");
    EXPECT_THROW(at.transcribeSamples({0.1F}), std::runtime_error);

    EXPECT_EQ(mock_whisper::state().pcm_to_mel_calls, 1);
    EXPECT_EQ(mock_whisper::state().lang_auto_detect_calls, 0);
    EXPECT_EQ(mock_whisper::state().full_calls, 0);
    EXPECT_EQ(at.getLanguage(), ""); // язык не должен кешироваться
}

TEST_F(AudioTranscriberTest, LangAutoDetectFailureThrowsAndSkipsFull) {
    mock_whisper::state().lang_auto_detect_id = -1;

    AudioTranscriber at("/m.bin");
    EXPECT_THROW(at.transcribeSamples({0.1F}), std::runtime_error);

    EXPECT_EQ(mock_whisper::state().lang_auto_detect_calls, 1);
    EXPECT_EQ(mock_whisper::state().full_calls, 0);
    EXPECT_EQ(at.getLanguage(), "");
}

TEST_F(AudioTranscriberTest, EmptyDetectedLanguageThrowsAndSkipsFull) {
    // whisper_lang_auto_detect вернул "валидный" id, но whisper_lang_str
    // для него не даёт строки -> detectLanguage вернёт "" -> должно бросить.
    mock_whisper::state().lang_auto_detect_id = 999;

    AudioTranscriber at("/m.bin");
    EXPECT_THROW(at.transcribeSamples({0.1F}), std::runtime_error);

    EXPECT_EQ(mock_whisper::state().full_calls, 0);
    EXPECT_EQ(at.getLanguage(), "");
}

TEST_F(AudioTranscriberTest, LangStrNullptrLeadsToThrow) {
    mock_whisper::state().lang_auto_detect_id = 0;
    mock_whisper::state().lang_str_returns_null = true;

    AudioTranscriber at("/m.bin");
    EXPECT_THROW(at.transcribeSamples({0.1F}), std::runtime_error);
    EXPECT_EQ(mock_whisper::state().full_calls, 0);
}

TEST_F(AudioTranscriberTest, WhisperFullFailureThrows) {
    mock_whisper::state().lang_auto_detect_id = 0;
    mock_whisper::state().full_result = -1;

    AudioTranscriber at("/m.bin");
    EXPECT_THROW(at.transcribeSamples({0.1F}), std::runtime_error);

    // Язык уже был определён и закеширован до вызова whisper_full.
    EXPECT_EQ(at.getLanguage(), "en");
    EXPECT_EQ(mock_whisper::state().full_calls, 1);
}

// ===========================================================================
// transcribeSamples — сборка результата из сегментов
// ===========================================================================

TEST_F(AudioTranscriberTest, MultipleSegmentsAreConcatenated) {
    mock_whisper::state().lang_auto_detect_id = 0;
    mock_whisper::state().segments = {"Hello ", "world", "!"};

    AudioTranscriber at("/m.bin");
    EXPECT_EQ(at.transcribeSamples({0.1F}), "Hello world!");
}

TEST_F(AudioTranscriberTest, NoSegmentsYieldsEmptyString) {
    mock_whisper::state().lang_auto_detect_id = 0;
    mock_whisper::state().segments = {};

    AudioTranscriber at("/m.bin");
    EXPECT_EQ(at.transcribeSamples({0.1F}), "");
    EXPECT_EQ(mock_whisper::state().full_calls, 1);
}

TEST_F(AudioTranscriberTest, SingleEmptySegmentYieldsEmptyString) {
    mock_whisper::state().lang_auto_detect_id = 0;
    mock_whisper::state().segments = {""};

    AudioTranscriber at("/m.bin");
    EXPECT_EQ(at.transcribeSamples({0.1F}), "");
}

// ===========================================================================
// Проверка whisper_full_params, переданных в whisper_full
// ===========================================================================

TEST_F(AudioTranscriberTest, WhisperFullParamsAreCorrect) {
    mock_whisper::state().lang_auto_detect_id = 0;
    mock_whisper::state().segments = {"hi"};

    AudioTranscriber at("/m.bin");
    at.transcribeSamples({0.1F});

    const auto& s = mock_whisper::state();
    EXPECT_EQ(s.last_full_strategy, WHISPER_SAMPLING_GREEDY);
    EXPECT_EQ(s.last_full_greedy_best_of, 1);
    EXPECT_FLOAT_EQ(s.last_full_temperature, 0.0F);
    EXPECT_FLOAT_EQ(s.last_full_temperature_inc, 0.0F);
    EXPECT_FALSE(s.last_full_translate);
    EXPECT_TRUE(s.last_full_no_context);
    EXPECT_TRUE(s.last_full_no_timestamps);
    EXPECT_FALSE(s.last_full_print_progress);
    EXPECT_FALSE(s.last_full_print_realtime);
    EXPECT_FALSE(s.last_full_print_timestamps);
    EXPECT_FALSE(s.last_full_print_special);
    EXPECT_FALSE(s.last_full_token_timestamps);
    EXPECT_FALSE(s.last_full_tdrz_enable);
    EXPECT_FALSE(s.last_full_detect_language);
}

TEST_F(AudioTranscriberTest, ThreadCountsAreConsistentAndBounded) {
    mock_whisper::state().lang_auto_detect_id = 0;
    mock_whisper::state().segments = {"hi"};

    AudioTranscriber at("/m.bin");
    at.transcribeSamples({0.1F, 0.2F, 0.3F, 0.4F});

    const auto& s = mock_whisper::state();
    EXPECT_GE(s.last_full_n_threads, 1);
    EXPECT_LE(s.last_full_n_threads, 4);
    EXPECT_EQ(s.last_full_n_threads, s.last_pcm_to_mel_threads);
}

// ===========================================================================
// Проброс количества сэмплов
// ===========================================================================

TEST_F(AudioTranscriberTest, SampleCountPropagatedToWhisper) {
    mock_whisper::state().lang_auto_detect_id = 0;
    mock_whisper::state().segments = {"hi"};

    AudioTranscriber at("/m.bin");
    at.transcribeSamples({0.1F, 0.2F, 0.3F, 0.4F, 0.5F});

    EXPECT_EQ(mock_whisper::state().last_pcm_to_mel_n_samples, 5);
    EXPECT_EQ(mock_whisper::state().last_full_n_samples, 5);
}

TEST_F(AudioTranscriberTest, SampleCountPropagatedPerCall) {
    mock_whisper::state().lang_auto_detect_id = 0;
    mock_whisper::state().segments = {"hi"};

    AudioTranscriber at("/m.bin");

    at.transcribeSamples({0.1F, 0.2F});
    EXPECT_EQ(mock_whisper::state().last_full_n_samples, 2);

    at.transcribeSamples({0.1F, 0.2F, 0.3F, 0.4F, 0.5F});
    EXPECT_EQ(mock_whisper::state().last_full_n_samples, 5);
}

// ===========================================================================
// transcribeSamplesDetailed — structured timestamps and tokens
// ===========================================================================

TEST_F(AudioTranscriberTest, DetailedEmptySamplesReturnsEmptyNoSpeech) {
    AudioTranscriber at("/m.bin");
    const auto result = at.transcribeSamplesDetailed({}, 12.5);
    EXPECT_TRUE(result.segments.empty());
    EXPECT_TRUE(result.noSpeech);
    EXPECT_DOUBLE_EQ(result.chunkStartSeconds, 12.5);
    EXPECT_DOUBLE_EQ(result.chunkEndSeconds, 12.5);
    EXPECT_EQ(mock_whisper::state().full_calls, 0);
}

TEST_F(AudioTranscriberTest, DetailedTranscriptionReturnsAbsoluteTimestampsAndTokens) {
    auto& s = mock_whisper::state();
    s.lang_auto_detect_id = 0; // en
    s.segments = {" Hello world! "};
    s.segment_t0 = {100};
    s.segment_t1 = {250};
    s.tokens = {{{" Hello", 100, 150, 0.9F},
                 {"<|endoftext|>", 150, 150, 0.1F},
                 {"   ", 150, 155, 0.0F},
                 {" world!", 160, 240, 0.8F}}};

    AudioTranscriber at("/m.bin");
    const auto result = at.transcribeSamplesDetailed({0.1F, 0.2F}, 10.0);

    EXPECT_EQ(s.last_full_language, "en");
    EXPECT_FALSE(s.last_full_no_timestamps);
    EXPECT_TRUE(s.last_full_token_timestamps);
    EXPECT_EQ(result.language, "en");
    EXPECT_EQ(result.model, "/m.bin");
    EXPECT_FALSE(result.noSpeech);
    EXPECT_DOUBLE_EQ(result.chunkStartSeconds, 10.0);
    EXPECT_DOUBLE_EQ(result.chunkEndSeconds, 12.5);
    ASSERT_EQ(result.segments.size(), 1U);
    const auto& segment = result.segments[0];
    EXPECT_EQ(segment.text, " Hello world! ");
    EXPECT_DOUBLE_EQ(segment.startSeconds, 11.0);
    EXPECT_DOUBLE_EQ(segment.endSeconds, 12.5);
    ASSERT_EQ(segment.words.size(), 2U);
    EXPECT_EQ(segment.words[0].text, "Hello");
    EXPECT_DOUBLE_EQ(segment.words[0].startSeconds, 11.0);
    EXPECT_DOUBLE_EQ(segment.words[0].endSeconds, 11.5);
    EXPECT_NEAR(segment.words[0].confidence, 0.9, 1e-6);
    EXPECT_EQ(segment.words[1].text, "world!");
    EXPECT_DOUBLE_EQ(segment.words[1].startSeconds, 11.6);
    EXPECT_DOUBLE_EQ(segment.words[1].endSeconds, 12.4);
    EXPECT_NEAR(segment.words[1].confidence, 0.8, 1e-6);
}

TEST_F(AudioTranscriberTest, DetailedTranscriptionWithNoSegmentsSetsNoSpeech) {
    auto& s = mock_whisper::state();
    s.lang_auto_detect_id = 0;
    s.segments = {};

    AudioTranscriber at("/m.bin");
    const auto result = at.transcribeSamplesDetailed({0.1F}, 5.0);
    EXPECT_TRUE(result.segments.empty());
    EXPECT_TRUE(result.noSpeech);
    EXPECT_DOUBLE_EQ(result.chunkStartSeconds, 5.0);
    EXPECT_DOUBLE_EQ(result.chunkEndSeconds, 5.0);
    EXPECT_EQ(s.full_calls, 1);
}

TEST_F(AudioTranscriberTest, DetailedTranscriptionPropagatesWhisperFailure) {
    auto& s = mock_whisper::state();
    s.lang_auto_detect_id = 0;
    s.full_result = -1;

    AudioTranscriber at("/m.bin");
    EXPECT_THROW(at.transcribeSamplesDetailed({0.1F}, 0.0), std::runtime_error);
}

// ===========================================================================
// Multi-sample language detection
// ===========================================================================

TEST_F(AudioTranscriberTest, DetectLanguageDeclaresAfterThreeUnanimousSamples) {
    auto& s = mock_whisper::state();
    s.lang_auto_detect_sequence = {1, 1, 1}; // ru
    const std::vector<std::vector<float>> samples = {{0.1F}, {0.2F}, {0.3F}, {0.4F}, {0.5F},
                                                     {0.6F}, {0.7F}, {0.8F}, {0.9F}, {1.0F}};

    AudioTranscriber at("/m.bin");
    const auto result = at.detectLanguage(samples);

    EXPECT_TRUE(result.determined);
    EXPECT_EQ(result.language, "ru");
    EXPECT_DOUBLE_EQ(result.agreement, 1.0);
    EXPECT_EQ(result.samplesAnalyzed, 3U);
    EXPECT_EQ(s.lang_auto_detect_calls, 3);
    EXPECT_EQ(s.pcm_to_mel_calls, 3);
    EXPECT_EQ(at.getLanguage(), ""); // detection does not change active language
}

TEST_F(AudioTranscriberTest, DetectLanguageUsesFiveSamplesForEightyPercent) {
    auto& s = mock_whisper::state();
    // 3 samples disagree; at 5 samples 4/5 = 80% agree on en.
    s.lang_auto_detect_sequence = {0, 1, 0, 0, 0};
    const std::vector<std::vector<float>> samples = {{0.1F}, {0.2F}, {0.3F},
                                                     {0.4F}, {0.5F}, {0.6F}};

    AudioTranscriber at("/m.bin");
    const auto result = at.detectLanguage(samples);

    EXPECT_TRUE(result.determined);
    EXPECT_EQ(result.language, "en");
    EXPECT_DOUBLE_EQ(result.agreement, 0.8);
    EXPECT_EQ(result.samplesAnalyzed, 5U);
    EXPECT_EQ(s.lang_auto_detect_calls, 5);
}

TEST_F(AudioTranscriberTest, DetectLanguageUsesTenSamplesForEightyPercent) {
    auto& s = mock_whisper::state();
    // 3 samples disagree, 5 samples fall under 80%, 10 samples reach 8/10.
    s.lang_auto_detect_sequence = {2, 2, 0, 2, 0, 2, 2, 2, 2, 2};
    std::vector<std::vector<float>> samples(10);
    for (auto& sample : samples) {
        sample = {0.1F};
    }

    AudioTranscriber at("/m.bin");
    const auto result = at.detectLanguage(samples);

    EXPECT_TRUE(result.determined);
    EXPECT_EQ(result.language, "de"); // id 2
    EXPECT_DOUBLE_EQ(result.agreement, 0.8);
    EXPECT_EQ(result.samplesAnalyzed, 10U);
    EXPECT_EQ(s.lang_auto_detect_calls, 10);
}

TEST_F(AudioTranscriberTest, DetectLanguageReportsUndeterminedBelowEightyPercent) {
    auto& s = mock_whisper::state();
    s.lang_auto_detect_sequence = {0, 1, 2, 0, 1, 2, 0, 1, 2, 0}; // max 4/10
    std::vector<std::vector<float>> samples(10);
    for (auto& sample : samples) {
        sample = {0.1F};
    }

    AudioTranscriber at("/m.bin");
    const auto result = at.detectLanguage(samples);

    EXPECT_FALSE(result.determined);
    EXPECT_EQ(result.language, "");
    EXPECT_EQ(result.samplesAnalyzed, 10U);
    EXPECT_LT(result.agreement, 0.8);
    EXPECT_EQ(s.lang_auto_detect_calls, 10);
}

TEST_F(AudioTranscriberTest, DetectLanguageStopsAtAvailableSamples) {
    auto& s = mock_whisper::state();
    s.lang_auto_detect_sequence = {0, 1, 0, 0}; // 4 samples, 3/4 = 75%
    const std::vector<std::vector<float>> samples = {{0.1F}, {0.2F}, {0.3F}, {0.4F}};

    AudioTranscriber at("/m.bin");
    const auto result = at.detectLanguage(samples);

    EXPECT_FALSE(result.determined);
    EXPECT_EQ(result.language, "");
    EXPECT_EQ(result.samplesAnalyzed, 4U);
    EXPECT_EQ(s.lang_auto_detect_calls, 4);
}

TEST_F(AudioTranscriberTest, DetectLanguageEmptyInputDoesNotCallWhisper) {
    AudioTranscriber at("/m.bin");
    const auto result = at.detectLanguage({{}, {}});
    EXPECT_FALSE(result.determined);
    EXPECT_EQ(result.language, "");
    EXPECT_EQ(result.samplesAnalyzed, 0U);
    EXPECT_EQ(mock_whisper::state().pcm_to_mel_calls, 0);
    EXPECT_EQ(mock_whisper::state().lang_auto_detect_calls, 0);
}
