/**
 * @file trace-integrator.h
 * @brief Shared path integration and progressive image accumulation.
 */

#ifndef NXR_RENDER_TRACER_TRACE_INTEGRATOR_H
#define NXR_RENDER_TRACER_TRACE_INTEGRATOR_H

#include "trace-device.h"
#include "trace-gpu-work.h"
#include "trace-emitters.h"
#include "trace-environment.h"
#include "trace-guides.h"
#include "trace-sampling.h"
#include "trace-tile-cursor.h"
#include "../core/color.h"

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace XOS::Nerion::Detail {

class TraceTileScratch;
class TraceAdaptiveSampling;

/**
 * @brief Retain full-frame sample sums and reusable query state for one backend.
 */
class TraceIntegrator final {
public:

    /**
     * @brief Initialize an empty frame and its environment sampling distribution.
     * @param scene Prepared scene borrowed for the lifetime of this integrator.
     * @param options Per-image sampling and scheduling controls.
     * @param query Owned batch query function.
     * @param nodes CPU visibility hierarchy borrowed for this job, unused on integrated devices.
     * @param cpu Whether the query supports concurrent CPU tiles.
     * @param denoise Whether to accumulate auxiliary denoising guides.
     * @param stop Cancellation of scene preparation or rendering.
     * @param tileRenderer Optional GPU kernel integrating whole paths and returning tile sums.
     * @param indexedPixels Whether the device accepts a compact list of pixel indices.
     */
    TraceIntegrator(
        const TraceScene&          scene,
        const TraceOptions&        options,
        TraceQueries&&             query,
        std::span<const TraceNode> nodes,
        bool                       cpu,
        bool                       denoise,
        TraceStopToken             stop,
        TraceTileRenderer          tileRenderer  = {},
        bool                       indexedPixels = false);

    /**
     * @brief Release accumulated pixels and any cooperative tile scratch buffers.
     */
    ~TraceIntegrator();

    /**
     * @brief Finish a full-frame sampling interval using the available device and workers.
     * @param first First sample index, inclusive.
     * @param end One past the last sample index.
     * @param stop Cancellation of the pass.
     */
    void RenderPass(unsigned first, unsigned end, TraceStopToken stop);

    /**
     * @brief Find the next statistical check or the fixed sample limit.
     * @param samples Completed sample index below the configured limit.
     * @return Last sample allowed in the current statistical group.
     */
    [[nodiscard]] unsigned NextCheck(unsigned samples) const noexcept;

    /**
     * @brief On a cooperative event loop, render one small tile from a sampling interval.
     * @param cursor Current logical tile and progress within it.
     * @param first First sample index, inclusive.
     * @param end One past the last sample index.
     * @param stop Cancellation of the pass.
     * @return True when every tile in this pass has finished.
     */
    [[nodiscard]] bool RenderCooperativeTile(
        TraceTileCursor& cursor,
        unsigned         first,
        unsigned         end,
        TraceStopToken   stop);

    /**
     * @brief Borrow the frame's premultiplied radiance and coverage sums.
     * @return Sample sums available between passes.
     */
    [[nodiscard]] std::span<const Color> Accumulated() const noexcept {
        return pixels_;
    }

    /**
     * @brief Resolve a pixel using its own adaptive count or the current fixed sample count.
     * @param pixel Pixel to resolve in row-major order.
     * @param samples Completed samples per pixel in fixed-sample mode.
     * @return Finite straight-alpha linear pixel.
     */
    [[nodiscard]] Color Resolve(std::size_t pixel, unsigned samples) const;

    /**
     * @brief Report total path work and convergence at a completed pass.
     * @param samples Completed samples per pixel in fixed-sample mode.
     * @return Sampling statistics for the current frame.
     */
    [[nodiscard]] TraceSampling Sampling(unsigned samples) const noexcept;

    /**
     * @brief Return true when adaptive sampling has retired every tile.
     */
    [[nodiscard]] bool Converged() const noexcept;

    /**
     * @brief Borrow denoising features after the last sample pass.
     * @return First-hit features, or empty arrays when disabled.
     */
    [[nodiscard]] const TraceGuides& Guides() const noexcept {
        return guides_;
    }

    /**
     * @brief Report whether the selected device evaluates path transport.
     * @return True when material evaluation, lighting and path accumulation run on the GPU.
     */
    [[nodiscard]] bool UsesDeviceIntegration() const noexcept {
        return bool(tile_renderer_);
    }

    /**
     * @brief Consume the render's sums as a straight-alpha HDR frame.
     * @param stop Cancellation checked during the final conversion.
     * @return The full image, or an empty buffer when cancelled.
     */
    [[nodiscard]] std::vector<Color> Finish(TraceStopToken stop);

private:

    /**
     * @brief Reuse path queues for serial integration and cooperative CPU slices.
     * @return Scratch owned exclusively by this job's calling thread.
     */
    [[nodiscard]] TraceTileScratch& SerialScratch();

    /**
     * @brief Submit one slice and reduce the work limit after recoverable allocation failures.
     * @param pixel First linear pixel index.
     * @param extent Dimensions of the slice in the device output buffer.
     * @param first Inclusive start sample.
     * @param end Exclusive end sample.
     * @param stop Cancellation token for the device submission.
     * @param indices Optional mapping from the slice to disjoint frame pixels.
     * @return False if this slice must be retried at a smaller size.
     */
    [[nodiscard]] bool SubmitSlice(
        std::size_t                    pixel,
        PixelSize                      extent,
        unsigned                       first,
        unsigned                       end,
        TraceStopToken                 stop,
        std::span<const std::uint32_t> indices = {});

    /**
     * @brief Submit only active pixels, grouping disjoint adaptive tiles in one dispatch.
     * @param first Inclusive start sample.
     * @param end Exclusive end sample.
     * @param stop Cancellation token checked between slices.
     */
    void RenderIndexedPass(unsigned first, unsigned end, TraceStopToken stop);

    /**
     * @brief Owned job inputs and immutable scene borrowed from the render job.
     */
    const TraceScene& scene_;
    TraceOptions      options_;
    TraceQueries      query_;

    /**
     * @brief Share the CPU intersector's immutable BVH with on-demand material probes.
     */
    std::span<const TraceNode> nodes_;

    /**
     * @brief Optional device integrator and immutable light sampling state.
     */
    TraceTileRenderer tile_renderer_;
    TraceGpuWork      gpu_work_;
    TraceEnvironment  environment_;
    TraceEmitters     emitters_;

    /**
     * @brief Per-pixel accumulated radiance and optional first-hit features.
     */
    std::vector<Color>                     pixels_;
    TraceGuides                            guides_;
    std::unique_ptr<TraceTileScratch>      serial_scratch_;
    std::unique_ptr<TraceAdaptiveSampling> adaptive_;
    bool                                   cpu_{}, denoise_{};

    /**
     * @brief Reusable list of active pixels and the device capability that enables gathering.
     */
    std::vector<std::uint32_t> active_pixels_;
    bool                       indexed_pixels_{};
};

/**
 * @brief Normalize one sum to straight alpha and mean coverage.
 * @param sum Premultiplied radiance and accumulated coverage.
 * @param samples Number of completed samples per pixel.
 * @return Resolved scene-linear RGB and alpha.
 * @throws TraceException If radiance or coverage is not finite.
 */
[[nodiscard]] Color ResolveTracePixel(Color sum, unsigned samples);

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_TRACER_TRACE_INTEGRATOR_H
