/**
 * @file subscribe-options.h
 * @brief Controls fallback sampling and clock-change detection.
 */

#ifndef NXR_PLATFORM_BACKEND_STATUS_SUBSCRIBE_OPTIONS_H
#define NXR_PLATFORM_BACKEND_STATUS_SUBSCRIBE_OPTIONS_H

#include <chrono>

namespace XOS::Platform {

/**
 * @brief Controls fallback sampling and clock-change detection.
 */
struct SubscribeOptions {
    /**
     * @brief Delay between fallback samples. Native notifications can trigger an earlier read.
     * @details Use milliseconds::max() to wait for notifications, reconnection or cancellation
     * without scheduling an additional periodic read.
     */
    std::chrono::milliseconds interval_ = std::chrono::seconds(2);
    /**
     * @brief Minimum inferred wall-clock jump. Explicit OS clock-change notifications bypass this
     * threshold.
     */
    std::chrono::milliseconds clock_jump_threshold_ = std::chrono::seconds(1);
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_STATUS_SUBSCRIBE_OPTIONS_H
