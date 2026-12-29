#pragma once

/**
 * @file
 * @brief Whisper speech-to-text wrapper with plain and structured results.
 * @addtogroup group_core_audio
 * @{
 */

#include "reader/Sync/Transcript.hpp"

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

/**
 * @brief Result of multi-sample language detection.
 */
struct LanguageDetectionResult {
    /// Detected ISO-639-1 language code, or empty if detection was inconclusive.
    std::string language;
    /// True when a language was selected with the required consensus.
    bool determined = false;
    /// Fraction of analyzed samples that agreed on @ref language (0..1).
    double agreement = 0.0;
    /// Number of audio samples examined before deciding.
    std::size_t samplesAnalyzed = 0;
};

/**
 * @brief Provides audio transcription using the Whisper speech recognition model.
 *
 * The class processes audio samples and returns the recognized text.
 * The Whisper model is initialized during object construction.
 *
 * The transcription language is stored inside the object. On the first
 * call to transcribeSamples() (or the first call after changeLanguage(""))
 * it is auto-detected from the audio and cached for subsequent calls.
 * For reliable audiobook detection, callers should pass excerpts from
 * different positions to detectLanguage(); the first few minutes of an
 * audiobook are often music or a title that is ambiguous across languages.
 * The caller may override the detected language at any time via
 * changeLanguage().
 *
 * Uses the PImpl idiom to hide implementation details.
 */
class AudioTranscriber {
  public:
    /**
     * @brief Constructs an AudioTranscriber instance.
     *
     * Initializes the Whisper model from the specified file. The
     * transcription language is left undetermined; it will be
     * auto-detected on the first transcription.
     *
     * @param modelPath Path to the Whisper model file.
     *
     * @throws std::runtime_error If the model initialization fails.
     */
    explicit AudioTranscriber(const std::string& modelPath);

    /**
     * @brief Destroys the AudioTranscriber instance.
     *
     * Releases the resources allocated by the Whisper context.
     */
    ~AudioTranscriber();

    /**
     * @brief Copy constructor is disabled.
     */
    AudioTranscriber(const AudioTranscriber&) = delete;

    /**
     * @brief Copy assignment operator is disabled.
     */
    AudioTranscriber& operator=(const AudioTranscriber&) = delete;

    /**
     * @brief Transcribes audio samples into text.
     *
     * On the first call (or the first call after changeLanguage("")) the
     * language is auto-detected from the audio and cached. Subsequent
     * calls reuse the cached language until it is changed explicitly.
     *
     * @param samples Audio samples (16 kHz, mono, float in [-1, 1]).
     *
     * @return Transcribed text. Returns an empty string if the input
     *         contains no samples.
     *
     * @throws std::runtime_error If language detection or audio
     *         processing fails.
     */
    std::string transcribeSamples(const std::vector<float>& samples);

    /**
     * @brief Detects the most likely language from several audio excerpts.
     *
     * Excerpts should come from different positions in the audiobook (not
     * just the opening minute). Detection proceeds in stages:
     * - 3 excerpts: declare immediately if all three agree;
     * - up to 5 excerpts: declare if at least 80% agree;
     * - up to 10 excerpts: declare if at least 80% agree;
     * - otherwise return an empty language with @c determined == false.
     *
     * This method does not change the active transcription language; use
     * changeLanguage() with the returned code when detection succeeds.
     *
     * @param samples Audio excerpts (each 16 kHz, mono, float in [-1, 1]).
     *                Empty excerpts are ignored.
     *
     * @return Detection result; @c language is empty when inconclusive.
     *
     * @throws std::runtime_error If Whisper fails while analyzing an excerpt.
     */
    LanguageDetectionResult detectLanguage(const std::vector<std::vector<float>>& samples);

    /**
     * @brief Transcribes samples and returns structured timestamps/tokens.
     *
     * Unlike transcribeSamples(), Whisper is asked for segment and token
     * timestamps. All returned times are absolute book times offset by
     * @p chunkStartSeconds (seconds). Token times are converted from
     * Whisper's centiseconds.
     *
     * @param samples Audio samples (16 kHz, mono, float in [-1, 1]).
     * @param chunkStartSeconds Absolute start time of the audio chunk.
     *
     * @return Structured transcript; empty if @p samples is empty or the
     *         model produced no speech. @c noSpeech is set when there are
     *         no segments and no error occurred.
     *
     * @throws std::runtime_error If language detection or audio
     *         processing fails.
     */
    TranscriptResult transcribeSamplesDetailed(const std::vector<float>& samples,
                                               double chunkStartSeconds = 0.0);

    /**
     * @brief Returns the currently active transcription language.
     *
     * @return ISO-639-1 language code (e.g. "ru", "en"), or an empty
     *         string if the language has not been determined yet
     *         (no transcription performed and no manual override).
     */
    std::string getLanguage() const;

    /**
     * @brief Manually overrides the transcription language.
     *
     * Passing an empty string resets auto-detection: the next call to
     * transcribeSamples() will detect the language from the audio again.
     *
     * @param language ISO-639-1 language code (case-insensitive), e.g.
     *                 "ru", "en". Empty string to reset auto-detection.
     *
     * @throws std::invalid_argument If @p language is non-empty and not
     *         a language code known to Whisper.
     */
    void changeLanguage(const std::string& language);

  private:
    class Impl;

    std::unique_ptr<Impl> pImpl;
};

/** @} */ // group_core_audio
