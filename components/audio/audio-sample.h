/**
 * @file audio-sample.h
 * @brief Describes an owned block of decoded PCM in its original layout.
 */

#ifndef NXR_COMPONENTS_AUDIO_AUDIO_SAMPLE_H
#define NXR_COMPONENTS_AUDIO_AUDIO_SAMPLE_H

#include <chrono>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace XOS {

/**
 * @brief PCM encoding used for the bytes of an audio sample.
 */
enum class AudioSampleFormat {
    U8,   ///< Unsigned 8-bit PCM.
    S16,  ///< Signed 16-bit PCM.
    S32,  ///< Signed 32-bit PCM.
    S64,  ///< Signed 64-bit PCM.
    F32,  ///< Single-precision floating-point PCM.
    F64,  ///< Double-precision floating-point PCM.
};

/**
 * @brief One decoded frame independent of the reader's lifetime.
 */
struct AudioSample {
    /**
     * @brief Native-endian PCM. Planar data stores consecutive channel planes without padding.
     */
    std::vector<std::byte> data_;

    /**
     * @brief Signed presentation time on the source timeline, if available.
     */
    std::optional<std::chrono::microseconds> timestamp_;

    /**
     * @brief Sample count per channel, sampling frequency in hertz, and channel count.
     */
    std::size_t frame_count_{};
    int         sample_rate_{};
    int         channel_count_{};

    /**
     * @brief Channel mapping when reported by the decoder.
     */
    std::string channel_layout_;

    /**
     * @brief PCM encoding and whether samples are planar or interleaved.
     */
    AudioSampleFormat format_{AudioSampleFormat::F32};
    bool              planar_{};
};

}  // namespace XOS

#endif
