#pragma once

#include <memory>
#include <string>
#include <vector>

/**
 * @brief Provides audio transcription using the Whisper speech recognition engine.
 *
 * AudioTranscriber initializes a Whisper model and uses it to convert
 * audio samples into text.
 *
 * The implementation uses the PImpl idiom to hide Whisper-specific
 * implementation details from the public interface.
 */
class AudioTranscriber {
  public:
    /**
     * @brief Initializes the transcription engine.
     *
     * Loads the Whisper model from the specified file and prepares
     * the transcription context.
     *
     * @param modelPath Path to the Whisper model file.
     *
     * @throws std::runtime_error If the model cannot be loaded or
     * the transcription context cannot be initialized.
     */
    explicit AudioTranscriber(const std::string& modelPath);

    /**
     * @brief Destroys the transcription engine and releases its resources.
     */
    ~AudioTranscriber();

    /**
     * @brief Copy construction is disabled.
     */
    AudioTranscriber(const AudioTranscriber&) = delete;

    /**
     * @brief Copy assignment is disabled.
     */
    AudioTranscriber& operator=(const AudioTranscriber&) = delete;

    /**
     * @brief Transcribes audio samples into text.
     *
     * Processes the provided audio samples using the initialized Whisper
     * model and returns the recognized text.
     *
     * The transcription language is configured as Russian.
     *
     * @param samples Audio samples represented as normalized floating-point
     * values.
     * @return Recognized text. Returns an empty string if the input is empty.
     *
     * @throws std::runtime_error If the transcription process fails.
     */
    std::string transcribeSamples(const std::vector<float>& samples);

  private:
    /// Forward declaration of the private implementation.
    class Impl;

    /// Pointer to the private implementation.
    std::unique_ptr<Impl> pImpl;
};
