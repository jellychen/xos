/**
 * @file trace-denoise.h
 * @brief Run the optional device-matched OIDN filter on HDR trace output.
 */

#ifndef NXR_RENDER_TRACER_TRACE_DENOISE_H
#define NXR_RENDER_TRACER_TRACE_DENOISE_H

#include "trace-cancellation.h"
#include "trace-denoise-quality.h"
#include "trace-guides.h"
#include "trace-result.h"
#include "../core/color.h"
#include "../core/pixel-size.h"

#include <string>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Test for a matching OIDN device without compiling a network.
 * @param device Explicit descriptor from the trace backend.
 * @return True when the adapter can be addressed by this OIDN runtime.
 */
[[nodiscard]] bool HasDenoiseAdapter(const TraceDeviceInfo& device);

/**
 * @brief Filter the HDR pixel buffer in place through OIDN when the build includes it.
 * @param result Selected physical device, straight-alpha pixels and filter diagnostics.
 * @param size Image dimensions.
 * @param guides First-hit albedo and normal for edge-aware denoising.
 * @param quality Configured filter quality and latency trade-off.
 * @param stop Render cancellation token.
 * @return True when the filter completed and output was applied.
 */
[[nodiscard]] bool DenoiseTraceImage(
    TraceResult&          result,
    PixelSize             size,
    const TraceGuides&    guides,
    TraceDenoiseQuality   quality,
    const TraceStopToken& stop);

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_TRACER_TRACE_DENOISE_H
