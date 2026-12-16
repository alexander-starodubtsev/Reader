#pragma once

#include <memory>
#include <string>
#include <vector>

/**
 * @brief Provides audio transcription using the Whisper speech recognition model.
 *
 * The class processes audio samples and returns the recognized text.
 * The Whisper model is initialized during object construction.
 *
 * The transcription language is stored inside the object. On the first
 * call to transcribeSamples() (or the first call after changeLanguage(""))
 * it is auto-detected from the audio and cached for subsequent calls.
 * The caller may override it at any time via changeLanguage().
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
