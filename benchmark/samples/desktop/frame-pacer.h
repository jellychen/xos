/**
 * @file frame-pacer.h
 * @brief Uses measured CPU and GPU work to pace the GLFW preview.
 */

#ifndef NXR_SAMPLES_DESKTOP_FRAME_PACER_H
#define NXR_SAMPLES_DESKTOP_FRAME_PACER_H

#include <algorithm>
#include <span>

namespace XOS::Nerion::sample {

/**
 * @brief Estimate a presentation interval that fits the chosen CPU and GPU shares.
 */
class FramePacer final {
public:

    /**
     * @brief Configure the maximum display rate and GPU execution share.
     * @param framesPerSecond Upper preview rate, or zero for no fixed limit.
     * @param gpuPercent GPU duty target as a percentage, or zero to ignore GPU timing.
     * @param cpuPercent Process CPU target as a percentage of the supplied CPU capacity, or zero.
     * @param cpuCores Number of logical cores used to interpret the process CPU target.
     */
    FramePacer(unsigned framesPerSecond, unsigned gpuPercent, unsigned cpuPercent,
               unsigned cpuCores = 1)
        : display_interval_(framesPerSecond == 0 ? 0 : 1.0 / framesPerSecond),
          gpu_share_(gpuPercent * 0.009),
          cpu_share_(cpuPercent * 0.009 * cpuCores) {
    }

    /**
     * @brief Update the estimated GPU duration with new command completion samples.
     * @param durations GPU durations in milliseconds, in completion order.
     */
    void Observe(std::span<const float> durations) noexcept {
        for (const auto milliseconds : durations) {
            const auto seconds = milliseconds * 0.001;
            // Track sustainable average cost without letting one slow frame depress preview rate.
            if (estimated_gpu_duration_ == 0) {
                estimated_gpu_duration_ = seconds;
            } else {
                estimated_gpu_duration_ += 0.125 * (seconds - estimated_gpu_duration_);
            }
        }
    }

    /**
     * @brief Update the process CPU time spent between successive frame submissions.
     */
    void ObserveCpu(double seconds) noexcept {
        if (seconds > 0) {
            estimated_cpu_duration_ =
                estimated_cpu_duration_ == 0
                    ? seconds
                    : estimated_cpu_duration_ + 0.125 * (seconds - estimated_cpu_duration_);
        }
    }

    /**
     * @brief Return the interval before submitting the next frame, in seconds.
     */
    [[nodiscard]] double Interval() const noexcept {
        const auto gpuInterval = gpu_share_ > 0 ? estimated_gpu_duration_ / gpu_share_ : 0;
        const auto cpuInterval = cpu_share_ > 0 ? estimated_cpu_duration_ / cpu_share_ : 0;
        return std::max({display_interval_, gpuInterval, cpuInterval});
    }

private:

    /**
     * @brief Minimum interval implied by the application's maximum display rate.
     */
    double display_interval_;

    /**
     * @brief Target GPU share with ten percent headroom for scheduling and duration variance.
     */
    double gpu_share_;

    /**
     * @brief Target process CPU share with the same scheduling headroom.
     */
    double cpu_share_;

    /**
     * @brief Smoothed GPU duration per submitted frame, expressed in seconds.
     */
    double estimated_gpu_duration_{};

    /**
     * @brief Smoothed process CPU time per submitted frame, in seconds.
     */
    double estimated_cpu_duration_{};
};

}  // namespace XOS::Nerion::sample
#endif
