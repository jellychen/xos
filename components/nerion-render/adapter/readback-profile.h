/**
 * @file readback-profile.h
 * @brief Optional timing of a synchronous offscreen submission and its pixel transfer.
 */

#ifndef NXR_RENDER_ADAPTER_READBACK_PROFILE_H
#define NXR_RENDER_ADAPTER_READBACK_PROFILE_H

#include <chrono>
#include <cstddef>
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
     * @brief Request the first clear, regular scene draw and output timing on Vulkan.
     */
    bool measure_scene_output_{};

    /**
     * @brief Restrict the first measured scene draw to one pixel, keeping its attachment extent.
     * @details Only enable on a diagnostic frame whose modified image will be discarded.
     */
    bool scene_single_pixel_{};

    /**
     * @brief GPU interval for the first explicit clear, if recorded.
     */
    std::optional<double> clear_ms_;

    /**
     * @brief GPU interval for the first regular scene draw, if recorded.
     */
    std::optional<double> scene_draw_ms_;

    /**
     * @brief GPU interval for the first output conversion, if recorded.
     */
    std::optional<double> output_ms_;

    /**
     * @brief Request separate GPU timestamps for a glass backdrop capture, if supported.
     */
    bool measure_transmission_capture_{};

    /**
     * @brief Zero-based index of the capture to time in submission order.
     */
    std::size_t transmission_capture_index_{};

    /**
     * @brief Restrict the timed glass range to one pixel for a fixed-cost comparison.
     * @details This Vulkan diagnostic intentionally changes the returned image. Use it on a
     *          separate benchmark frame whose output does not feed subsequent submissions.
     */
    bool transmission_single_pixel_{};

    /**
     * @brief GPU interval for the selected backdrop copy, including its transfer setup.
     */
    std::optional<double> transmission_copy_ms_;

    /**
     * @brief GPU interval for the selected backdrop mip chain and its layout transitions.
     */
    std::optional<double> transmission_mips_ms_;

    /**
     * @brief GPU interval for the selected glass draw range after its backdrop is ready.
     */
    std::optional<double> transmission_draw_ms_;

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
