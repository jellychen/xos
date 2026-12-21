/**
 * @file trace-denoise-quality.h
 * @brief Quality choices for the optional final OIDN filter.
 */

#ifndef NXR_RENDER_TRACER_TRACE_DENOISE_QUALITY_H
#define NXR_RENDER_TRACER_TRACE_DENOISE_QUALITY_H

namespace XOS::Nerion {

/**
 * @brief Control the performance and quality trade-off of final HDR denoising.
 */
enum class TraceDenoiseQuality {
    /**
     * @brief Use OIDN's high-quality final-frame filter.
     */
    HIGH,
    /**
     * @brief Balance filtering time and image quality.
     */
    BALANCED,
    /**
     * @brief Prioritize lower latency with an SDK that provides this mode.
     */
    FAST,
};

}  // namespace XOS::Nerion

#endif  // NXR_RENDER_TRACER_TRACE_DENOISE_QUALITY_H
