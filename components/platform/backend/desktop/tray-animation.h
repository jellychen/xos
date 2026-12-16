/**
 * @file tray-animation.h
 * @brief Provide immutable in-memory status notifier frames.
 */

#ifndef NXR_PLATFORM_BACKEND_DESKTOP_TRAY_ANIMATION_H
#define NXR_PLATFORM_BACKEND_DESKTOP_TRAY_ANIMATION_H

#include <atomic>
#include <cstdint>
#include <vector>

namespace XOS::Platform {

/**
 * @brief Shared Linux tray artwork. Freeze dimensions and pixels before registration.
 */
struct TrayAnimation {
    /**
     * @brief Square side in physical pixels, from 1 to 128.
     */
    unsigned side_ = 0;

    /**
     * @brief Up to 64 tightly packed, straight-alpha ARGB frames in network byte order.
     */
    std::vector<std::vector<std::uint8_t>> frames_;

    /**
     * @brief Only this index may change after publication. No pixel writes are synchronized.
     */
    std::atomic<unsigned> current_{0};
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_DESKTOP_TRAY_ANIMATION_H
