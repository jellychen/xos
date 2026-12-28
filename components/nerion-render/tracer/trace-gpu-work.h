/**
 * @file trace-gpu-work.h
 * @brief Bound device path dispatches using completed GPU work.
 */

#ifndef NXR_RENDER_TRACER_TRACE_GPU_WORK_H
#define NXR_RENDER_TRACER_TRACE_GPU_WORK_H

#include "trace-cancellation.h"
#include "trace-guides.h"
#include "trace-options.h"

#include <glm/vec4.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <span>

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
                                         std::min(initial_paths_, ceiling_) /
                                             std::max(1u, (options.max_bounces_ + 7u) / 8u))),
          pixel_limit_(target_.count() == 0 ? ceiling_ : std::min(ceiling_, initial_paths_)) {
    }

    /**
     * @brief Reserve a pixel slice with enough budget to amortize a short sample interval.
     * @param samples Number of samples remaining in the current pass.
     * @return Adaptive number of pixels in the next GPU slice.
     */
    [[nodiscard]] unsigned Pixels(unsigned samples) const noexcept {
        // A thread integrates its samples serially. Keep enough independent pixels for the
        // GPU before increasing the samples per thread, especially during expensive bounces.
        const auto lanes = target_.count() == 0 ? 1u : std::min(paths_, 16384u);
        return std::min(pixel_limit_, std::max(lanes, paths_ / std::clamp(samples, 1u, 8u)));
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
     * @brief Select a compact list of frame indices for one synchronous adaptive dispatch.
     * @param indices Pixels in output order, or an empty span for the regular tile layout.
     */
    void SetPixelIndices(std::span<const std::uint32_t> indices) noexcept {
        indices_ = indices;
    }

    /**
     * @brief Borrow the active pixel indices until this dispatch returns.
     */
    [[nodiscard]] std::span<const std::uint32_t> PixelIndices() const noexcept {
        return indices_;
    }

    /**
     * @brief Update the budget from one completed submission.
     * @param count Number of primary paths completed by the submission.
     * @param elapsed Measured execution time or host wait time without device timestamps.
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

    /**
     * @brief Attribute a single readback delay to all batches completed by that readback.
     * @param pixels Tile area, common to every dispatch.
     * @param batch Maximum samples per pixel submitted at once for this interval.
     * @param samples Total samples per pixel across the interval, including a partial tail.
     * @param elapsed Time from the first submission through the final readback.
     * @pre The interval completed without cancellation and 0 < batch <= samples.
     */
    void ObserveQueued(
        unsigned                            pixels,
        unsigned                            batch,
        unsigned                            samples,
        std::chrono::steady_clock::duration elapsed) noexcept {
        /*
         * Estimate one full batch at the measured path rate. A trailing
         * one-sample dispatch must not absorb the cost of all preceding
         * batches. Only the bounded dispatch size enters integer arithmetic.
         */
        const auto share = double(batch) / samples;
        Observe(
            pixels * batch,
            std::chrono::duration_cast<std::chrono::steady_clock::duration>(elapsed * share));
    }

    /**
     * @brief Attach first-hit images shared with the integrator for this job.
     * @param guides Full-frame storage, allocated only for guided denoising.
     * @param samples Requested SPP. Adaptive pixels receive their final weight at resolve.
     */
    void SetGuides(TraceGuides& guides, unsigned samples) noexcept {
        guides_ = &guides;
        weight_ = 1.0f / static_cast<float>(samples);
    }

    /**
     * @brief Return the number of float4 records for this tile's color and optional guides.
     * @param count Dense or compacted pixel count.
     * @return One plane during normal rendering and three during guided rendering.
     */
    [[nodiscard]] unsigned OutputCount(unsigned count) const noexcept {
        return guides_ ? count * 3u : count;
    }

    /**
     * @brief Signal the two extra planes in the high bit of the bounded lamp count.
     * @param count Number of packed lights.
     * @return Light count and first-hit flag for the current dispatch.
     */
    [[nodiscard]] unsigned LightWord(unsigned count) const noexcept {
        return guides_ ? count | 0x80000000u : count;
    }

    /**
     * @brief Merge first-hit sums with exactly the same pixel addressing as radiance.
     * @param first Top-left pixel in the destination image.
     * @param extent Cropped dimensions of the current tile.
     * @param width Frame stride in pixels.
     * @param planes Consecutive radiance, albedo and normal planes produced by the GPU.
     */
    void AccumulateGuides(
        std::size_t      first,
        PixelSize        extent,
        unsigned         width,
        const glm::vec4* planes) const;

private:

    /**
     * @brief Job-owned destination and sample normalization. No extra storage when disabled.
     */
    TraceGuides* guides_{};
    float        weight_{};

    /**
     * @brief Start with a bounded dispatch and limit timed readback buffers to 1 MiB of RGBA32F.
     *        Fast devices can grow their path budget by processing more samples per pixel.
     */
    static constexpr unsigned initial_paths_ = 65536;

    /**
     * @brief User path limit, target time, timing budget and device output storage limit in pixels.
     */
    unsigned                  ceiling_;
    std::chrono::milliseconds target_;
    unsigned                  paths_;
    unsigned                  pixel_limit_;

    /**
     * @brief Borrowed frame indices for the current slice, empty during a dense submission.
     */
    std::span<const std::uint32_t> indices_;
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

#endif  // NXR_RENDER_TRACER_TRACE_GPU_WORK_H
