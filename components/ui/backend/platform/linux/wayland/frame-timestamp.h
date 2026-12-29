/**
 * @file frame-timestamp.h
 * @brief Preserves compositor frame intervals across Wayland timestamp rollover.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_LINUX_WAYLAND_FRAME_TIMESTAMP_H
#define NXR_UI_BACKEND_PLATFORM_LINUX_WAYLAND_FRAME_TIMESTAMP_H

#include <cstdint>
#include <limits>
#include <optional>

namespace XOS::UI::Detail {

/**
 * @brief Unwrap a compositor's 32-bit millisecond clock for frame diagnostics.
 * @param latest Extended millisecond value for this surface, empty before its first callback.
 * @param timestamp Milliseconds from wl_callback.done, in the compositor's clock domain.
 * @return Extended microseconds, or no sample at a clock discontinuity.
 */
[[nodiscard]] inline std::optional<std::uint64_t> UpdateWaylandFrameTimestamp(
    std::optional<std::uint64_t>& latest,
    std::uint32_t                 timestamp) noexcept {
    if (!latest) {
        latest = timestamp;
    } else {
        const auto delta = timestamp - static_cast<std::uint32_t>(*latest);
        if (delta > std::numeric_limits<std::uint32_t>::max() / 2) {
            /*
             * Skip the interval across a reset instead of reporting a 49-day stall.
             */
            latest = timestamp;
            return {};
        }
        *latest += delta;
    }
    return *latest * 1000;
}

}

#endif
