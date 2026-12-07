/**
 * @file audio-mixer-stats.h
 * @brief Exposes counters for diagnosing real-time audio interruptions.
 */

#ifndef NXR_COMPONENTS_AUDIO_AUDIO_MIXER_STATS_H
#define NXR_COMPONENTS_AUDIO_AUDIO_MIXER_STATS_H

#include <cstdint>

namespace XOS {

/**
 * @brief Cumulative mixer counters observed independently and wrapping at 32 bits.
 */
struct AudioMixerStats {
    /**
     * @brief Blocks requested by the native output since the mixer was created.
     */
    std::uint32_t device_blocks_{};

    /**
     * @brief Device blocks that skipped at least one voice or an overlapping render call.
     */
    std::uint32_t contended_blocks_{};

    /**
     * @brief Rebuffering events across stream voices after initial playback.
     */
    std::uint32_t stream_underruns_{};
};

}  // namespace XOS

#endif
