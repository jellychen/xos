/**
 * @file audio-packet.h
 * @brief Describes an encoded audio packet extracted from a container.
 */

#ifndef NXR_COMPONENTS_AUDIO_AUDIO_PACKET_H
#define NXR_COMPONENTS_AUDIO_AUDIO_PACKET_H

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace XOS {

/**
 * @brief Encoded bytes and timing of a selected audio track's packet.
 */
struct AudioPacket {
    /**
     * @brief Elementary payload as returned by the container.
     */
    std::vector<std::byte> data_;

    /**
     * @brief Presentation time, decode time, and duration when supplied by the container.
     */
    std::optional<std::chrono::microseconds> timestamp_;
    std::optional<std::chrono::microseconds> decode_timestamp_;
    std::optional<std::chrono::microseconds> duration_;

    /**
     * @brief Decoder samples to discard at the beginning and end, when signaled.
     */
    std::uint32_t skip_samples_{};
    std::uint32_t discard_samples_{};

    /**
     * @brief Whether the container marks the packet as a key packet.
     */
    bool key_{};
};

}  // namespace XOS

#endif
