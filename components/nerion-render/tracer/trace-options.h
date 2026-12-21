/**
 * @file trace-options.h
 * @brief Per-image path tracing controls.
 */

#ifndef NXR_RENDER_TRACER_TRACE_OPTIONS_H
#define NXR_RENDER_TRACER_TRACE_OPTIONS_H

#include "trace-device-info.h"
#include "trace-denoise-quality.h"
#include "../core/pixel-size.h"

#include <cstdint>
#include <memory>
#include <optional>

namespace XOS::Nerion {

class ColorLut;

/**
 * @brief Primary-ray distribution for the pixel filter and physical aperture.
 */
enum class CameraSampling {
    /**
     * @brief Stratified lookup sequences matching the Cycles Classic sampler.
     */
    TABULATED_SOBOL,

    /**
     * @brief Generate scrambled Sobol points on demand without a sample table.
     */
    PROCEDURAL_SOBOL
};

/**
 * @brief Controls sampling, output and device selection for one render.
 */
struct TraceOptions {
    /**
     * @brief Output dimensions in pixels.
     */
    PixelSize size_{640, 480};

    /**
     * @brief Maximum stochastic paths per pixel. Fixed count when noise_threshold_ is zero.
     */
    unsigned samples_per_pixel_{64};

    /**
     * @brief Maximum scattering events. Zero still evaluates directly visible surfaces and light.
     */
    unsigned max_bounces_{8};

    /**
     * @brief CPU tile workers. Zero chooses the number of logical cores.
     */
    unsigned cpu_threads_{};

    /**
     * @brief Maximum primary paths or intersection queries per GPU dispatch.
     * @details Timed device integration starts at up to 65536 paths and grows only after
     *          measuring completed work. Set a lower ceiling for a shared or constrained GPU.
     */
    unsigned gpu_batch_size_{262144};

    /**
     * @brief Reproducible sampling seed, independent of CPU tile scheduling.
     */
    std::uint32_t seed_{1};

    /**
     * @brief Camera sampling strategy, independent of light and scattering samples.
     */
    CameraSampling camera_sampling_{CameraSampling::TABULATED_SOBOL};

    /**
     * @brief Exposure compensation in stops for the display image.
     */
    float exposure_{};

    /**
     * @brief Apply optional OIDN to the final linear HDR frame after sampling ends.
     * @details Match OIDN to the tracing device. If it cannot filter there, preserve the raw
     *          image and report denoise_error_. GPU requests never invoke the CPU filter.
     */
    bool denoise_{};

    /**
     * @brief Device policy. An explicit device reports errors through the completion callback.
     */
    TraceBackend backend_{TraceBackend::AUTO};

    /**
     * @brief Optional index returned by CheckBackend() for an explicit backend.
     * @details A job without an index prefers a discrete GPU within its capability tier.
     */
    std::optional<unsigned> device_index_;
    /**
     * @brief Intermediate preview interval in completed samples per pixel. Zero disables previews.
     * @details The terminal result replaces the preview at the final sample count.
     */
    unsigned progress_interval_spp_{};

    /**
     * @brief Optional maximum tile width and height in pixels. Both zero choose automatic tiling.
     * @details Tiles at image edges are cropped. The tile area must fit the GPU dispatch limit.
     */
    PixelSize tile_size_{};

    /**
     * @brief Require a GPU path integrator for this scene and report unsupported inputs.
     * @details With automatic selection, try only devices with a compatible device integrator.
     */
    bool require_gpu_integration_{};

    /**
     * @brief Legacy compatibility flag, ignored. GPU jobs always use the selected integrator.
     * @details Select TraceBackend::CPU explicitly for host tracing.
     */
    bool allow_host_fallback_{};

    /**
     * @brief Target GPU path submission time in milliseconds.
     * @details The scheduler adjusts tile slices and sample batches within gpu_batch_size_.
     *          Zero uses the fixed path budget. Completion time also depends on the scene
     *          and GPU queue load.
     */
    unsigned gpu_dispatch_target_ms_{8};

    /**
     * @brief Relative standard error target for premultiplied linear RGB and absolute alpha.
     * @details Zero disables adaptive sampling. With 0.02, for example, every pixel in a tile
     *          must meet a 2% estimated error target twice before its tile stops. RGB uses a
     *          minimum reference intensity of 0.01 so dark pixels have an absolute tolerance.
     */
    float noise_threshold_{};

    /**
     * @brief Minimum samples per pixel before checking convergence, limited by the SPP budget.
     */
    unsigned min_samples_per_pixel_{32};

    /**
     * @brief Maximum samples per precision check after the initial convergence checks.
     * @details Accepted range is 1 to 64. The preview interval does not change this schedule.
     */
    unsigned adaptive_batch_spp_{32};

    /**
     * @brief Select the final denoising quality when denoise_ is enabled.
     */
    TraceDenoiseQuality denoise_quality_{TraceDenoiseQuality::HIGH};

    /**
     * @brief Use first-hit guides on backends that provide them. False filters HDR color alone.
     */
    bool denoise_guides_{true};

    /**
     * @brief Filter glossy indirect paths after low-density scattering to reduce caustic noise.
     * @details One applies the default glossy filtering strength. Zero preserves the authored
     * roughness.
     */
    float filter_glossy_{1};

    /**
     * @brief Use the device image table when every active path texture fits.
     * @details Disable to compare against packed texels on the same tracing backend.
     * This option never changes forward rendering or selects another device.
     */
    bool allow_bindless_{true};

    /**
     * @brief Optional postprocess color transform for previews and display images.
     * @details Applied before exposure. Linear frame data remains available ungraded.
     */
    std::shared_ptr<const ColorLut> color_grade_;

    /**
     * @brief Select a device previously returned by the capability probe.
     * @param device Device descriptor with the backend and its local index.
     */
    void UseDevice(const TraceDeviceInfo& device) noexcept {
        backend_      = device.backend_;
        device_index_ = device.index_;
    }
};

}  // namespace XOS::Nerion

#endif  // NXR_RENDER_TRACER_TRACE_OPTIONS_H
