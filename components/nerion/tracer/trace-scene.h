/**
 * @file trace-scene.h
 * @brief Immutable inputs and ray geometry for one job.
 */

#ifndef NXR_TRACER_TRACE_SCENE_H
#define NXR_TRACER_TRACE_SCENE_H

#include "trace-cancellation.h"
#include "trace-face.h"
#include "trace-options.h"
#include "trace-primitive.h"
#include "trace-vertex.h"
#include "../adapter/draw.h"
#include "../adapter/scene-lighting.h"
#include "../scene/clipping-plane.h"

#include <array>
#include <memory>
#include <optional>
#include <vector>

namespace XOS::Nerion {

class Camera;
class Scene;

namespace Detail {

/**
 * @brief Sixteen rows of GGX directional albedo followed by one cosine-weighted average row.
 */
using TraceGgxTable = std::array<glm::vec4, 68>;

/**
 * @brief Retains existing draw snapshots and builds world-space query buffers on the worker.
 */
struct TraceScene {
    /**
     * @brief Resolved camera and frustum in left, right, bottom, top order.
     */
    glm::vec3            eye_{}, forward_{}, right_{}, up_{};
    std::array<float, 4> bounds_{};
    float                near_{}, far_{};
    bool                 orthographic_{};

    /**
     * @brief Scattering PDF below which subsequent glossy lobes are broadened.
     */
    float filter_glossy_{};

    /**
     * @brief Immutable shared lookup used to compensate energy lost between metal microfacets.
     */
    const TraceGgxTable* ggx_{};

    /**
     * @brief Light placements and indirect irradiance in world coordinates.
     */
    SceneLighting lighting_;

    /**
     * @brief Scene-wide half spaces and the material clipping policy.
     */
    std::vector<ClippingPlane> planes_;
    bool                       local_clipping_{};

    /**
     * @brief Independent sky and IBL textures, gains and inverse unit quaternions in XYZW order.
     */
    std::shared_ptr<const Texture> environment_, sky_;
    float                          environment_intensity_{}, sky_intensity_{};
    glm::vec4                      environment_rotation_{0, 0, 0, 1};
    glm::vec4                      sky_rotation_{0, 0, 0, 1};

    /**
     * @brief Normalized atlas level for camera misses, from sharp to diffuse.
     */
    float sky_level_{};

    /**
     * @brief Clear color used for primary rays that escape without a visible sky.
     */
    Color background_{0, 0, 0, 0};

    /**
     * @brief Retained draw data and the derived intersection and shading streams.
     */
    std::vector<Draw>           draws_;
    std::vector<TracePrimitive> primitives_;
    std::vector<TraceFace>      faces_;
    std::vector<TraceVertex>    vertices_;
};

/**
 * @brief Capture camera and immutable draw packets from the scene.
 * @param scene Source scene, borrowed only during this call.
 * @param camera Camera borrowed only during this call.
 * @param options Output settings determining the active projection.
 * @return Job inputs safe to move to a worker.
 */
[[nodiscard]] TraceScene
CaptureTraceScene(const Scene& scene, const Camera& camera, const TraceOptions& options);

/**
 * @brief Transform captured geometry into query and interpolation streams.
 * @param scene Captured inputs to expand in world space.
 * @param stop Cancellation token checked between mesh blocks.
 */
void PrepareTraceGeometry(TraceScene& scene, TraceStopToken stop);

/**
 * @brief Refresh material-dependent lighting tables even when geometry is unchanged.
 * @param scene Worker-owned draw snapshot.
 */
void PrepareTraceTables(TraceScene& scene);

}  // namespace Detail
}  // namespace XOS::Nerion

#endif  // NXR_TRACER_TRACE_SCENE_H
