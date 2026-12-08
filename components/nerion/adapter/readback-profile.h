/**
 * @file readback-profile.h
 * @brief Optional timing of a synchronous offscreen submission and its pixel transfer.
 */

#ifndef NXR_ADAPTER_READBACK_PROFILE_H
#define NXR_ADAPTER_READBACK_PROFILE_H

#include <chrono>
#include <optional>

namespace XOS::Nerion::Detail {

/**
 * @brief Timings in milliseconds, with the GPU interval nested in the CPU completion interval.
 * @details Pass a fresh value to Device::Readback for diagnostics. GPU time excludes the final
 * pixel transfer and is absent when the driver does not provide a valid timestamp.
 */
struct ReadbackProfile {
    /**
     * @brief Monotonic host clock for CPU measurements.
     */
    using Clock = std::chrono::steady_clock;

    /**
     * @brief CPU device preparation and encoding after the compositor produced the frame plan.
     */
    double encode_ms_{};

    /**
     * @brief Measured GPU render commands before the final copy or glReadPixels.
     */
    std::optional<double> gpu_render_ms_;

    /**
     * @brief Host time from submission through the synchronous transfer and CPU conversion.
     */
    double complete_ms_{};

    /**
     * @brief Convert a monotonic interval to a floating point count of milliseconds.
     * @param start Inclusive beginning of the host interval.
     * @return Time elapsed through this call.
     */
    [[nodiscard]] static double Elapsed(Clock::time_point start) noexcept {
        return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    }
};

}  // namespace XOS::Nerion::Detail
#endif
