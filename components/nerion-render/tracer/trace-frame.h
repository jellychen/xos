/**
 * @file trace-frame.h
 * @brief Shared frame validation and output conversion for offline integrators.
 */

#ifndef NXR_RENDER_TRACER_TRACE_FRAME_H
#define NXR_RENDER_TRACER_TRACE_FRAME_H

#include "trace-options.h"
#include "trace-cancellation.h"
#include "trace-result.h"
#include "../core/color.h"
#include "../core/image.h"

#include <span>

namespace XOS::Nerion {

class Camera;
class Scene;

namespace Detail {

struct TraceFrameCache;

#if !NXR_RENDER_TRACER_COOPERATIVE
/**
 * @brief Integrate directly without creating an extra worker for a synchronous request.
 * @param scene Scene borrowed during capture.
 * @param camera Active projection and world pose.
 * @param options Validated during capture and borrowed for the frame.
 * @param cache Optional slot for warm device resources. Null disables reuse.
 * @return Owned frame or a categorized failure.
 */
[[nodiscard]] TraceResult RenderTraceFrame(
    const Scene&        scene,
    const Camera&       camera,
    const TraceOptions& options,
    TraceFrameCache*    cache);
#endif

/**
 * @brief Check size and sampling limits independently of native adapter availability.
 * @param options Frame settings before scene capture.
 * @throws std::invalid_argument For invalid settings.
 */
void ValidateTraceFrame(const TraceOptions& options);

/**
 * @brief Apply the native filmic transform to a resolved external frame.
 * @param pixels Finite straight-alpha pixels in top-down order.
 * @param options Validated dimensions and exposure.
 * @return Owned display image.
 * @throws std::invalid_argument For a mismatched pixel count.
 */
[[nodiscard]] Image DisplayTraceFrame(std::span<const Color> pixels, const TraceOptions& options);

}
}

#endif
