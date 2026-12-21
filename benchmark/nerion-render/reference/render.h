/**
 * @file render.h
 * @brief Explicit offline graph execution on an installed Cycles host.
 */

#ifndef NXR_NERION_RENDER_BACKEND_CYCLES_RENDER_H
#define NXR_NERION_RENDER_BACKEND_CYCLES_RENDER_H

#include "../../../components/nerion-render/tracer/trace-options.h"
#include "../../../components/nerion-render/tracer/trace-result.h"

#include <filesystem>

namespace XOS::Nerion {

class Scene;
class Camera;

namespace Detail {

/**
 * @brief Submit a frozen frame to a trusted Cycles executable.
 * @param scene Borrowed scene in the same coordinate space as the camera.
 * @param camera Active lens and pose.
 * @param options Requested device, sampling and display settings.
 * @param executable Absolute path to the host executable.
 * @return Complete frame and device metadata.
 * @throws std::exception For invalid settings, unsupported features or runtime failures.
 */
[[nodiscard]] TraceResult RenderCycles(
    const Scene&                 scene,
    const Camera&                camera,
    const TraceOptions&          options,
    const std::filesystem::path& executable);

}
}

#endif
