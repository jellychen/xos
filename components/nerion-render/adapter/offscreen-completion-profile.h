/**
 * @file offscreen-completion-profile.h
 * @brief Host and optional GPU timings for one completed render without a pixel transfer.
 */

#ifndef NXR_RENDER_ADAPTER_OFFSCREEN_COMPLETION_PROFILE_H
#define NXR_RENDER_ADAPTER_OFFSCREEN_COMPLETION_PROFILE_H

#include "readback-profile.h"

#include <optional>

namespace XOS::Nerion::Detail {

/**
 * @brief Optional offscreen frame timings in milliseconds, measured on the submission thread.
 * @details Pass a fresh value to Device::RenderOffscreenAndWait. A driver can issue work during
 * encoding or submission. The wait interval is host time, which can include scheduling latency.
 */
struct OffscreenCompletionProfile {
    /**
     * @brief Acquire reusable resources, wait for previous readers and prepare this frame.
     */
    double prepare_ms_{};

    /**
     * @brief Encode this frame's graphics commands.
     */
    double encode_ms_{};

    /**
     * @brief Close and explicitly enqueue a command buffer where applicable.
     */
    double submit_ms_{};

    /**
     * @brief Wait for this frame's GPU work to complete after the final command is issued.
     */
    double wait_ms_{};

    /**
     * @brief GPU command duration when timestamps are supported and enabled by the device.
     * @details This interval can overlap the host submit and wait intervals.
     */
    std::optional<double> gpu_render_ms_{};

    /**
     * @brief Record an interval and start the following interval at the same instant.
     * @param from Inclusive start of the interval to record, updated to its end.
     * @return Elapsed host time in milliseconds.
     */
    [[nodiscard]] static double Lap(ReadbackProfile::Clock::time_point& from) noexcept {
        const auto end     = ReadbackProfile::Clock::now();
        const auto elapsed = std::chrono::duration<double, std::milli>(end - from).count();
        from               = end;
        return elapsed;
    }
};

}  // namespace XOS::Nerion::Detail
#endif  // NXR_RENDER_ADAPTER_OFFSCREEN_COMPLETION_PROFILE_H
