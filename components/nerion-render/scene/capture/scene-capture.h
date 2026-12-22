/**
 * @file scene-capture.h
 * @brief Immutable world-space inputs to triangle-based rendering.
 */

#ifndef NXR_RENDER_SCENE_CAPTURE_SCENE_CAPTURE_H
#define NXR_RENDER_SCENE_CAPTURE_SCENE_CAPTURE_H

#include "capture-shading.h"
#include "captured-face.h"
#include "captured-triangle.h"
#include "captured-vertex.h"
#include "../../adapter/draw.h"
#include "../../adapter/scene-lighting.h"
#include "../../adapter/shadow-plan.h"
#include "../../core/pixel-size.h"
#include "../clipping-plane.h"

#include <array>
#include <memory>
#include <stdexcept>
#include <vector>

namespace XOS::Nerion {

class Camera;
class Scene;

namespace Detail {

/**
 * @brief Retain draw snapshots and their independent world-space vertex and triangle streams.
 */
struct SceneCapture {
    /**
     * @brief Resolved camera and frustum in left, right, bottom, top order.
     */
    glm::vec3            eye_{}, forward_{}, right_{}, up_{};
    std::array<float, 4> bounds_{};
    float                near_{}, far_{};
    bool                 orthographic_{};

    /**
     * @brief Entrance pupil radius and axial distance to the focus plane in metres.
     */
    glm::vec2 lens_{0, 1};

    /**
     * @brief Light placements and indirect irradiance in world coordinates.
     */
    SceneLighting lighting_;

    /**
     * @brief Optional forward atlas. Path captures always resolve visibility at ray hits.
     * @details Standalone caster packets follow the camera range and must skip color draws.
     */
    std::unique_ptr<ShadowPlan> shadows_;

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
    std::vector<Draw>             draws_;
    std::vector<CapturedTriangle> primitives_;
    std::vector<CapturedFace>     faces_;
    std::vector<CapturedVertex>   vertices_;

    /**
     * @brief Unnormalized graph tangents indexed like vertices, allocated only
     * through the last draw requesting a generated shading or anisotropy frame.
     */
    std::vector<glm::vec3> generated_tangents_;

    /**
     * @brief Local rest positions through the last mesh needing undeformed coordinates.
     */
    std::vector<glm::vec3> rest_positions_;

    /**
     * @brief Union of live geometry inputs in the captured job.
     */
    unsigned geometry_fields_{};
};

/**
 * @brief Report missing CPU access to an atlas required by the scene.
 */
class MissingRadianceAtlas final : public std::runtime_error {
public:

    using std::runtime_error::runtime_error;
};

/**
 * @brief Freeze the camera, lights, environment and draw packets for triangle expansion.
 * @param scene Source scene borrowed for the duration of collection.
 * @param camera Source camera with a finite projection.
 * @param size Output extent used for framing and level selection.
 * @param shading Select the material variant before resolving per-draw inputs.
 * @return Owned draw snapshots with no mutable object references.
 * @throws std::invalid_argument For an invalid projection, image size or environment.
 * @throws MissingRadianceAtlas When the requested sky or lighting image is unavailable.
 * @throws std::length_error For an unrepresentable number of draw packets.
 */
[[nodiscard]] SceneCapture
CaptureScene(const Scene& scene, const Camera& camera, PixelSize size, CaptureShading shading);

}  // namespace Detail
}  // namespace XOS::Nerion

#endif  // NXR_RENDER_SCENE_CAPTURE_SCENE_CAPTURE_H
