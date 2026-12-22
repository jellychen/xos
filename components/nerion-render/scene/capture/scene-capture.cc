/**
 * @file scene-capture.cc
 * @brief Collect immutable surface inputs independently of the rendering device.
 */

#include "scene-capture.h"
#include "capture-vector.h"
#include "../../renderable/reflector.h"
#include "../ibl/rotation.h"
#include "../lod-history.h"
#include "../transforms.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace XOS::Nerion::Detail {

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
SceneCapture
CaptureScene(const Scene& scene, const Camera& camera, PixelSize size, CaptureShading shading) {
    if (size.width_ <= 0 || size.height_ <= 0) {
        throw std::invalid_argument("Scene capture requires positive dimensions");
    }
    const auto   aspect = static_cast<float>(size.width_) / static_cast<float>(size.height_);
    SceneCapture captured;
    const auto   pose = camera.Pose();
    captured.eye_     = CaptureVector(pose.eye_);
    captured.forward_ = glm::normalize(CaptureVector(pose.forward_));
    captured.right_   = glm::normalize(glm::cross(captured.forward_, CaptureVector(pose.up_)));
    captured.up_      = glm::cross(captured.right_, captured.forward_);
    captured.bounds_  = camera.Bounds(aspect);
    captured.lens_    = camera.Lens(aspect);
    const auto [radius, distance] = std::pair{captured.lens_.x, captured.lens_.y};
    if (!std::isfinite(radius) || radius < 0 || !std::isfinite(distance) || distance <= 0 ||
        !std::isfinite(radius * camera.NearPlane() / distance)) {
        throw std::invalid_argument("Invalid camera lens");
    }
    const auto eye                        = captured.eye_;
    const auto [left, right, bottom, top] = captured.bounds_;
    if (!std::isfinite(glm::dot(captured.forward_, captured.forward_)) ||
        !std::isfinite(glm::dot(captured.right_, captured.right_)) || !std::isfinite(eye.x) ||
        !std::isfinite(eye.y) || !std::isfinite(eye.z) || !(right > left && top > bottom) ||
        !std::isfinite(right - left) || !std::isfinite(top - bottom)) {
        throw std::invalid_argument("Invalid camera pose or projection");
    }
    captured.near_         = camera.NearPlane();
    captured.far_          = camera.FarPlane();
    captured.orthographic_ = camera.IsOrthographic();
    const auto planes      = scene.ClippingPlanes();
    captured.planes_.assign(planes.begin(), planes.end());
    captured.local_clipping_ = scene.local_clipping_enabled_;
    captured.background_     = scene.BackgroundColor().value_or(Color{0, 0, 0, 0});
    auto& background         = captured.background_;
    if (!std::isfinite(background.r_) || !std::isfinite(background.g_) ||
        !std::isfinite(background.b_) || !std::isfinite(background.a_)) {
        throw std::invalid_argument("Scene capture requires finite background color and coverage");
    }
    background.a_ = std::clamp(background.a_, 0.0f, 1.0f);
    /*
     * Rotate directions into the authored panorama before sampling. Bake
     * the inverse once for both the importance distribution and path hits.
     */
    const auto lookup = [](const PanoramaRotation& angles) {
        if (!std::isfinite(angles.x_) || !std::isfinite(angles.y_) || !std::isfinite(angles.z_)) {
            throw std::invalid_argument("Scene capture requires finite panorama angles");
        }
        const auto q = glm::conjugate(EnvironmentToWorld(angles));
        return glm::vec4{q.x, q.y, q.z, q.w};
    };
    if (scene.environment_) {
        if (!std::isfinite(scene.environment_intensity_)) {
            throw std::invalid_argument(
                "Scene capture requires finite environment rotation and intensity");
        }
        captured.environment_           = scene.environment_->RadianceAtlas(false);
        captured.environment_intensity_ = std::max(0.0f, scene.environment_intensity_);
        captured.environment_rotation_  = lookup(scene.EnvironmentRotation());
        if (!captured.environment_ && captured.environment_intensity_ > 0) {
            throw MissingRadianceAtlas{
                "Scene capture requires a CPU-readable radiance atlas for IBL"};
        }
    }
    if (scene.background_environment_) {
        if (!std::isfinite(scene.background_intensity_) ||
            !std::isfinite(scene.background_blurriness_)) {
            throw std::invalid_argument(
                "Scene capture requires finite sky rotation, intensity and blur");
        }

        /*
         * The prefilter bakes roughness = 1 - sqrt(1 - level). Invert it once for both
         * CPU and device camera rays. Lighting rays still use the sharp radiance atlas.
         */
        const float blur        = std::clamp(scene.background_blurriness_, 0.0f, 1.0f);
        captured.sky_level_     = blur * (2.0f - blur);
        captured.sky_           = scene.background_environment_->RadianceAtlas(blur > 0);
        captured.sky_intensity_ = std::max(0.0f, scene.background_intensity_);
        captured.sky_rotation_  = lookup(scene.BackgroundRotation());
        if (scene.background_environment_->UniformRadiance()) {
            /*
             * Store a constant primary miss in the existing full-precision
             * background record. Secondary rays still sample the lighting atlas.
             */
            captured.sky_.reset();
        } else if (!captured.sky_ && captured.sky_intensity_ > 0) {
            throw MissingRadianceAtlas{
                "Scene capture requires a CPU-readable radiance atlas for the background sky"};
        }
    }

    /*
     * Resolve groups, inherited opacity, LOD and instance overrides once. Retain
     * off-screen geometry and leave pass scheduling to each consumer.
     * Unit viewport scale keeps the world-to-clip matrix invertible when
     * projecting local clipping planes into the light and camera passes.
     */
    LodHistory                  previous, current;
    std::vector<RasterMaterial> clipping;
    (void)AppendSceneDraws(
        scene,
        camera,
        aspect,
        ClipScale{1, 1, 0, 0},
        size,
        size,
        true,
        1.0f,
        static_cast<float>(size.height_),
        captured.draws_,
        clipping,
        captured.lighting_,
        captured.shadows_,
        previous,
        current,
        false,
        nullptr,
        shading,
        false);
    if (captured.shadows_) {
        /*
         * The forward shader consumes the explicit light table. Environment
         * illumination is sampled separately without synthetic light slots.
         */
        auto& raster = captured.shadows_->uniforms_.raster_;
        raster.x     = static_cast<float>(size.height_);
        raster.w     = scene.IsHighQualityRenderingEnabled() ? 1.f : 0.f;
    }
    for (auto& draw : captured.draws_) {
        if (draw.reflector_ && !scene.override_material_) {
            /*
             * Preserve a reflector as a mirror after detaching its scene object.
             */
            MeshStandardMaterial mirror;
            mirror.color_     = draw.reflector_->Options().color_;
            mirror.metalness_ = 1.0f;
            mirror.roughness_ = 0.0f;
            mirror.side_      = draw.Material().Side();
            mirror.opacity_   = draw.Material().Opacity();
            draw.material_    = DrawMaterial{MeshMaterial{std::move(mirror)}};
        }
        draw.object_    = nullptr;
        draw.reflector_ = nullptr;
    }
    if (captured.draws_.size() >= std::numeric_limits<std::uint32_t>::max()) {
        throw std::length_error("Scene exceeds the draw index range");
    }
    return captured;
}

}  // namespace XOS::Nerion::Detail
