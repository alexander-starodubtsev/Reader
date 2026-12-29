#pragma once

/**
 * @file
 * @brief Target sample rate/channel/format for audio decoding.
 * @addtogroup group_core_audio
 * @{
 */

#include <cstdint>

/**
 * @brief Defines the target audio format used by the Decoder.
 *
 * Specifies the sample rate, number of channels, and sample format
 * to which audio files are converted during decoding.
 *
 * Provides predefined configurations for speech recognition
 * and audio playback.
 */
struct AudioTarget {
    /**
     * @brief Supported audio sample formats.
     */
    enum class SampleFormat : uint8_t {
        /** 32-bit floating-point samples normalized to [-1.0, 1.0]. */
        F32,

        /** 16-bit signed integer samples. */
        S16,
    };

    /**
     * @brief Target sample rate in Hz.
     */
    int sampleRate = 16000;

    /**
     * @brief Number of audio channels.
     */
    int channels = 1;

    /**
     * @brief Target sample format.
     */
    SampleFormat format = SampleFormat::F32;

    /**
     * @brief Creates an audio format suitable for Whisper.
     *
     * @return AudioTarget configured for 16 kHz, mono, F32 audio.
     */
    static AudioTarget whisper() { return {16000, 1, SampleFormat::F32}; }

    /**
     * @brief Creates an audio format suitable for playback.
     *
     * @return AudioTarget configured for 48 kHz, stereo, F32 audio.
     */
    static AudioTarget playback() { return {48000, 2, SampleFormat::F32}; }
};

/** @} */ // group_core_audio
