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
 * Uses the PImpl idiom to hide implementation details.
 */
class AudioTranscriber {
  public:
    /**
     * @brief Constructs an AudioTranscriber instance.
     *
     * Initializes the Whisper model from the specified file.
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
     * Processes the provided audio samples using the Whisper model.
     * Language detection is disabled, and Russian is used as the
     * transcription language.
     *
     * @param samples Audio samples represented as floating-point values.
     *
     * @return Transcribed text. Returns an empty string if the input
     *         contains no samples.
     *
     * @throws std::runtime_error If audio processing fails.
     */
    std::string transcribeSamples(const std::vector<float>& samples);

  private:
    class Impl;

    std::unique_ptr<Impl> pImpl;
};
