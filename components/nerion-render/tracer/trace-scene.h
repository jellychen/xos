/**
 * @file trace-scene.h
 * @brief Immutable inputs and ray geometry for one job.
 */

#ifndef NXR_RENDER_TRACER_TRACE_SCENE_H
#define NXR_RENDER_TRACER_TRACE_SCENE_H

#include "trace-cancellation.h"
#include "trace-options.h"
#include "trace-film.h"
#include "trace-primitive.h"
#include "../scene/capture/scene-capture.h"

#include <optional>
#include <vector>

namespace XOS::Nerion {

class Camera;
class Scene;

namespace Detail {

/**
 * @brief Retains existing draw snapshots and builds world-space query buffers on the worker.
 */
struct TraceScene : SceneCapture {
    /**
     * @brief Scattering PDF below which subsequent glossy lobes are broadened.
     */
    float filter_glossy_{};

    /**
     * @brief Table budget and shared immutable sampling planes. Zero selects procedural points.
     */
    unsigned  samples_{1};
    TraceFilm film_;

    /**
     * @brief Optional per-vertex curvature and island identity through the last requesting draw.
     */
    std::vector<glm::vec2> mesh_topology_;

    /**
     * @brief Exact scene-linear incident radiance before gain for a direction-independent sky.
     * @details The camera field remains independent. Empty for a directional environment.
     */
    std::optional<glm::vec3> uniform_environment_;

    /**
     * @brief Pixel spacing on the camera near plane, before lens jitter.
     */
    glm::vec2 film_step_{};
};

/**
 * @brief Capture camera and immutable draw packets from the scene.
 * @param scene Source scene, borrowed only during this call.
 * @param camera Camera borrowed only during this call.
 * @param options Output settings determining the active projection.
 * @return Job inputs safe to move to a worker.
 * @throws TraceException If a required radiance atlas cannot be read.
 * @throws std::invalid_argument For an invalid projection or scene.
 * @throws std::length_error For an unrepresentable draw count.
 */
[[nodiscard]] TraceScene
CaptureTraceScene(const Scene& scene, const Camera& camera, const TraceOptions& options);

/**
 * @brief Transform captured geometry into query and interpolation streams.
 * @param scene Captured inputs to expand in world space.
 * @param stop Cancellation token checked between mesh blocks.
 * @throws std::runtime_error If deformation cannot be resolved.
 * @throws std::length_error For unrepresentable triangle or vertex indices.
 */
void PrepareTraceGeometry(TraceScene& scene, TraceStopToken stop);

}  // namespace Detail
}  // namespace XOS::Nerion

#endif  // NXR_RENDER_TRACER_TRACE_SCENE_H
