/**
 * @file trace-options.h
 * @brief Keep the preview and the final render on the same GPU integration path.
 */
#ifndef APP_SR3D_MODEL_TRACE_OPTIONS_H
#define APP_SR3D_MODEL_TRACE_OPTIONS_H

#include "components/nerion/tracer/trace-options.h"
#include <algorithm>

namespace XOS::Sr3d::Detail {

/**
 * @brief Set a shared quality target without allowing a CPU fallback.
 * @param size Requested image size, in pixels.
 * @param samples Samples per pixel.
 * @param bounces Maximum path depth.
 * @param denoise Request guided GPU denoising after integration.
 * @param cache Document-local acceleration storage.
 * @return Options for a single snapshot of the scene.
 */
[[nodiscard]] inline Nerion::TraceOptions TraceOptionsFor(
    Nerion::PixelSize                   size,
    int                                 samples,
    int                                 bounces,
    bool                                denoise,
    std::shared_ptr<Nerion::TraceCache> cache) {
    Nerion::TraceOptions options;
    options.size_                      = size;
    options.backend_                   = Nerion::TraceBackend::AUTO;
    options.require_gpu_integration_   = true;
    options.cache_                     = std::move(cache);
    options.samples_per_pixel_         = samples;
    options.max_bounces_               = bounces;
    options.denoise_                   = denoise;
    options.denoise_guides_            = true;
    options.denoise_quality_           = Nerion::TraceDenoiseQuality::HIGH;
    options.preview_first_sample_      = true;
    options.progress_interval_spp_     = std::max(1, samples / 16);
    options.retain_geometry_on_cancel_ = true;
    return options;
}

}
#endif
