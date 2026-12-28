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
#include "../scene/capture/captured-normal.h"
#include "../scene/capture/scene-capture.h"

#include <array>
#include <memory>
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

    /**
     * @brief Immutable importance weights supplied by an exclusive synchronous cache.
     * @details One-off and asynchronous jobs compute their own table on the render worker.
     */
    std::shared_ptr<const std::vector<float>> environment_cdf_{};

    /**
     * @brief A source may contribute after the last scattering or surface sample.
     */
    bool volume_emission_{};

    /**
     * @brief World minima and maxima per draw for parallel shadow edges.
     * @details Empty unless an orthographic camera and a distant light can produce
     * coincident slab exits. Retained independently of the device's BVH layout.
     */
    std::vector<std::array<glm::vec3, 2>> shadow_bounds_;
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
 * @param precision Normal encoding for transport or unquantized scene exchange.
 * @throws std::runtime_error If deformation cannot be resolved.
 * @throws std::length_error For unrepresentable triangle or vertex indices.
 */
void PrepareTraceGeometry(
    TraceScene&    scene,
    TraceStopToken stop,
    CapturedNormal precision = CapturedNormal::FLOAT32);

}  // namespace Detail
}  // namespace XOS::Nerion

#endif  // NXR_RENDER_TRACER_TRACE_SCENE_H
