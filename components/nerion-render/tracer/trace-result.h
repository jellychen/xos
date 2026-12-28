/**
 * @file trace-result.h
 * @brief Image and backend metadata produced by an asynchronous trace.
 */

#ifndef NXR_RENDER_TRACER_TRACE_RESULT_H
#define NXR_RENDER_TRACER_TRACE_RESULT_H

#include "trace-device-info.h"
#include "trace-error.h"
#include "trace-sampling.h"
#include "../core/color.h"
#include "../core/image.h"

#include <optional>
#include <string>
#include <vector>

namespace XOS::Nerion {

/**
 * @brief Owns the render result or its terminal failure.
 */
struct TraceResult {
    /**
     * @brief Display-ready, filmic tone-mapped sRGB pixels in top-down RGBA8 order.
     */
    Image image_;

    /**
     * @brief Finite top-down linear HDR radiance and coverage, with optional denoising applied.
     */
    std::vector<Color> linear_pixels_;

    /**
     * @brief Backend that intersected the rays used to produce the image.
     */
    TraceBackend backend_{TraceBackend::AUTO};

    /**
     * @brief Runtime intersection device, when a backend was initialized.
     */
    std::optional<TraceDeviceInfo> device_;

    /**
     * @brief Whether transport and accumulation ran in a GPU kernel on the reported device.
     */
    bool gpu_integration_{};

    /**
     * @brief Unique images in the completed job's path texture table. Zero for packed data.
     */
    unsigned bindless_texture_count_{};

    /**
     * @brief Indicates whether the optional OIDN filter ran successfully.
     */
    bool denoised_{};

    /**
     * @brief OIDN failure or availability diagnostic when denoising was requested.
     */
    std::string denoise_error_;

    /**
     * @brief Indicates that cancellation was observed before completion.
     */
    bool cancelled_{};

    /**
     * @brief Stable error category for applications that distinguish failures programmatically.
     */
    TraceError error_code_{};

    /**
     * @brief Setup or execution error. Empty after success or cancellation.
     */
    std::string error_;

    /**
     * @brief Final path count and whether the requested precision was reached.
     */
    TraceSampling sampling_;

    /**
     * @brief True only after the filter completed on the selected GPU.
     */
    bool gpu_denoise_{};

    /**
     * @brief Whether the successful filter consumed both first-hit images.
     */
    bool denoise_guides_{};

    /**
     * @brief Actual OIDN physical device name, empty if no image was filtered.
     */
    std::string denoise_device_;

    /**
     * @brief Elapsed milliseconds including OIDN setup, transfers and filtering.
     */
    double denoise_ms_{};

    /**
     * @brief Whether this synchronous frame reused the previous triangle hierarchy.
     * @details All samples are integrated again, including when the graph is unchanged.
     */
    bool acceleration_reused_{};

    /**
     * @brief Test whether the callback received a complete image.
     * @return True for a successful render, including a render with a denoising warning.
     */
    [[nodiscard]] explicit operator bool() const noexcept {
        return !cancelled_ && error_code_ == TraceError::NONE && !image_.pixels_.empty();
    }
};

}  // namespace XOS::Nerion

#endif  // NXR_RENDER_TRACER_TRACE_RESULT_H
