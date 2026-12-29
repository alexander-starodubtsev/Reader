#pragma once

/**
 * @file
 * @brief Multi-position audiobook language detection helper.
 * @addtogroup group_app_services
 * @{
 */

#include "reader/Audio/AudioTranscriber.hpp"

#include <string>

class AudioFilesBase;

/**
 * @brief Detects the spoken language of an audiobook from several positions.
 *
 * Decodes short excerpts spread across the book (skipping the opening region
 * for long books) and delegates to AudioTranscriber::detectLanguage(), which
 * applies the staged 3 -> 5 -> 10 excerpt consensus rules.
 *
 * Heavy: loads the Whisper model and decodes audio. Call off the UI thread.
 *
 * @param audio Prepared audiobook metadata.
 * @param modelPath Whisper model file path.
 * @return Detection result; empty language when inconclusive.
 *
 * @throws std::runtime_error If model loading or audio decoding fails.
 */
LanguageDetectionResult detectBookLanguage(AudioFilesBase& audio, const std::string& modelPath);

/** @} */ // group_app_services
