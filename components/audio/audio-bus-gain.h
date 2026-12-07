/**
 * @file audio-bus-gain.h
 * @brief Latches one shared bus gain for all voices mixed in the same block.
 */

#ifndef NXR_COMPONENTS_AUDIO_AUDIO_BUS_GAIN_H
#define NXR_COMPONENTS_AUDIO_AUDIO_BUS_GAIN_H

#include <atomic>
#include <cstdint>

namespace XOS::Detail {

/**
 * @brief Stable bus gain updated by the host and latched by the serialized renderer.
 */
struct AudioBusGain {
    /**
     * @brief Initialize a mixer bus with its initial linear multiplier.
     * @param gain Initial multiplier.
     */
    explicit AudioBusGain(float gain) noexcept : pending_(gain) {
    }

    /**
     * @brief Get the multiplier used by every voice on the bus in the current block.
     * @param block Current mixer block sequence, starting at one.
     * @return Gain latched by this block's first voice.
     * @pre The caller holds its mixer's render lock.
     */
    [[nodiscard]] float Read(std::uint64_t block) noexcept {
        if (block_ != block) {
            block_ = block;
            gain_  = pending_.load(std::memory_order_relaxed);
        }
        return gain_;
    }

    /**
     * @brief New gain published by the control path.
     */
    std::atomic<float> pending_;

    /**
     * @brief Renderer-owned sequence and multiplier for the most recently used block.
     */
    std::uint64_t block_{};
    float         gain_{};
};

}  // namespace XOS::Detail

#endif
