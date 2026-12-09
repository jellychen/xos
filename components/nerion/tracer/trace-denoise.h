/**
 * @file trace-denoise.h
 * @brief Run the optional CPU OIDN filter on HDR trace output.
 */

#ifndef NXR_TRACER_TRACE_DENOISE_H
#define NXR_TRACER_TRACE_DENOISE_H

#include "trace-cancellation.h"
#include "trace-denoise-quality.h"
#include "trace-guides.h"
#include "../core/color.h"
#include "../core/pixel-size.h"

#include <string>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Filter the HDR pixel buffer in place through OIDN when the build includes it.
 * @param pixels Top-down straight-alpha HDR pixels, with alpha retained by the filter.
 * @param size Image dimensions.
 * @param guides First-hit albedo and normal for edge-aware denoising.
 * @param quality Configured filter quality and latency trade-off.
 * @param stop Render cancellation token.
 * @param error Denoise diagnostic when the requested filter could not be applied.
 * @return True when the filter completed and output was applied.
 */
[[nodiscard]] bool DenoiseTraceImage(
    std::vector<Color>&   pixels,
    PixelSize             size,
    const TraceGuides&    guides,
    TraceDenoiseQuality   quality,
    const TraceStopToken& stop,
    std::string&          error);

}  // namespace XOS::Nerion::Detail

#endif  // NXR_TRACER_TRACE_DENOISE_H
