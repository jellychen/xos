/**
 * @file trace-gpu-work.h
 * @brief Bound device path dispatches using completed GPU work.
 */

#ifndef NXR_TRACER_TRACE_GPU_WORK_H
#define NXR_TRACER_TRACE_GPU_WORK_H

#include "trace-options.h"
#include "trace-cancellation.h"

#include <algorithm>
#include <chrono>

namespace XOS::Nerion::Detail {

/**
 * @brief Adapt the path count per submission as the device and scene are measured.
 */
class TraceGpuWork final {
public:

    /**
     * @brief Start with a conservative budget for deep paths.
     * @param options Validated per-job path limit and target submission time.
     */
    explicit TraceGpuWork(const TraceOptions& options) noexcept
        : ceiling_(options.gpu_batch_size_),
          target_(options.gpu_dispatch_target_ms_),
          paths_(
              target_.count() == 0 ? ceiling_
                                   : std::max(
                                         1u,
                                         std::min(65536u, ceiling_) /
                                             std::max(1u, (options.max_bounces_ + 7u) / 8u))),
          pixel_limit_(ceiling_) {
    }

    /**
     * @brief Reserve a pixel slice with enough budget to amortize a short sample interval.
     * @param samples Number of samples remaining in the current pass.
     * @return Adaptive number of pixels in the next GPU slice.
     */
    [[nodiscard]] unsigned Pixels(unsigned samples) const noexcept {
        return std::min(pixel_limit_, std::max(1u, paths_ / std::clamp(samples, 1u, 8u)));
    }

    /**
     * @brief Reduce device output storage for this job after a failed slice.
     * @param pixels Number of pixels in the slice that exhausted device resources.
     * @return True if a smaller slice can be tried.
     */
    [[nodiscard]] bool ReducePixelLimit(unsigned pixels) noexcept {
        if (pixels <= 1) {
            return false;
        }
        pixel_limit_ = std::min(pixel_limit_, pixels / 2u);
        return true;
    }

    /**
     * @brief Select a bounded sample batch for an already allocated tile.
     * @param pixels Nonzero number of pixels in the tile.
     * @param remaining Number of samples still to submit for the tile.
     * @return Samples per pixel for the next dispatch.
     */
    [[nodiscard]] unsigned Samples(unsigned pixels, unsigned remaining) const noexcept {
        return std::min({remaining, 64u, std::max(1u, paths_ / pixels)});
    }

    /**
     * @brief Update the budget from one completed submission.
     * @param count Number of primary paths completed by the submission.
     * @param elapsed Submission to completion, including any wait on the device.
     */
    void Observe(unsigned count, std::chrono::steady_clock::duration elapsed) noexcept {
        if (target_.count() == 0 || elapsed <= std::chrono::steady_clock::duration::zero()) {
            return;
        }
        const auto ratio = std::chrono::duration<double>(target_).count() /
                           std::chrono::duration<double>(elapsed).count();
        if (ratio < 0.9 || (ratio > 1.4 && count >= paths_ / 2u)) {
            // Reduce immediately after a slow submission. Limit growth when simple areas end.
            const auto bound = ratio < 1 ? paths_ : std::min(ceiling_, paths_ * 2u);
            // Avoid falling below a workgroup in response to queue or readback delay.
            const auto floor = std::min(bound, 64u);
            paths_ = static_cast<unsigned>(std::clamp(count * ratio, double(floor), double(bound)));
        }
    }

private:

    /**
     * @brief User path limit, target time, timing budget and device output storage limit in pixels.
     */
    unsigned                  ceiling_;
    std::chrono::milliseconds target_;
    unsigned                  paths_;
    unsigned                  pixel_limit_;
};

/**
 * @brief Submit and time successive GPU work units for a pixel slice.
 * @tparam Submit Blocking submission operation for one complete sample batch.
 * @param work Per-job device work limit.
 * @param pixels Number of pixels in the current tile.
 * @param first Starting sample index.
 * @param end Exclusive sample index.
 * @param stop Cancellation checked at each dispatch boundary.
 * @param submit Operation taking the start sample and number of samples per pixel.
 */
template <class Submit>
void RunTraceGpuBatches(
    TraceGpuWork&  work,
    unsigned       pixels,
    unsigned       first,
    unsigned       end,
    TraceStopToken stop,
    const Submit&  submit) {
    for (auto sample = first; sample < end && !stop.stop_requested();) {
        const auto batch = work.Samples(pixels, end - sample);
        const auto start = std::chrono::steady_clock::now();
        submit(sample, batch);
        if (!stop.stop_requested()) {
            work.Observe(pixels * batch, std::chrono::steady_clock::now() - start);
        }
        sample += batch;
    }
}

}  // namespace XOS::Nerion::Detail

#endif  // NXR_TRACER_TRACE_GPU_WORK_H
