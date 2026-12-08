/**
 * @file scene.h
 * @brief Root of a 3D scene. Add shared Object3D children and render it with a camera.
 */

#ifndef NXR_SCENE_SCENE_H
#define NXR_SCENE_SCENE_H

#include "../core/color.h"
#include "../physics/world-options.h"
#include "../postprocess/post-effect.h"
#include "../postprocess/ssaa-options.h"
#include "../postprocess/render-pixelated-options.h"
#include "../postprocess/taa-options.h"
#include "../postprocess/screen-space-ambient-occlusion-options.h"
#include "../postprocess/screen-space-indirect-light-options.h"
#include "../postprocess/screen-space-reflection-options.h"
#include "fog/exp2.h"
#include "fog/linear.h"
#include "clipping-plane.h"
#include "object-3d.h"
#include "ibl/environment-box.h"
#include "ibl/environment.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace XOS::Nerion {

class PhysicsWorld;
class MeshMaterial;

/**
 * @brief Root of a 3D scene. Add shared Object3D children and render it with a camera.
 */
class Scene final : public Object3D {
public:

    /**
     * @brief Number of simultaneous scene-wide clipping half-spaces supported by a View.
     */
    static constexpr std::size_t clipping_plane_limit_ = kSceneClippingPlaneLimit;

    /**
     * @brief Clip camera draws against every supplied plane in world space.
     * @param planes Active half-spaces, copied into the Scene. Pass an empty span to clear them.
     * @throws std::invalid_argument For invalid equations or more than clipping_plane_limit_
     * planes.
     */
    void SetClippingPlanes(std::span<const ClippingPlane> planes);

    /**
     * @brief Borrow the scene-wide half-spaces until the next SetClippingPlanes call.
     */
    [[nodiscard]] std::span<const ClippingPlane> ClippingPlanes() const noexcept {
        return clipping_planes_;
    }

    /**
     * @brief Enable material clipping planes in camera draws and opted-in shadow casters.
     */
    bool local_clipping_enabled_{};

    /**
     * @brief Render meshes, native lines and sprites with a shared camera material.
     * @details Set with std::make_shared<MeshMaterial>(MeshNormalMaterial{}), for example.
     * Materials with allow_override_ disabled keep their authored surface. Reset the pointer
     * to restore authored camera shading. Shadow maps continue to use the caster's own material.
     */
    std::shared_ptr<const MeshMaterial> override_material_;

    /**
     * @brief Start a fresh, scene-owned physics world and register the authored descendants.
     * @param options Initial gravity, fixed step, substep limit and enabled state.
     * @return World owned by this Scene until replaced or disabled.
     * @throws std::logic_error If Bullet is unavailable in the build.
     */
    PhysicsWorld& EnablePhysics(const PhysicsWorldOptions& options = {});

    /**
     * @brief Detach scene bodies and release their world. Use PhysicsWorld::SetEnabled to pause.
     */
    void DisablePhysics() noexcept;

    /**
     * @brief Borrow the configured world after reconciling pending edits, or return nullptr.
     */
    [[nodiscard]] PhysicsWorld* GetPhysicsWorld();

    /**
     * @brief Apply pending physics edits and advance the Scene once on the host update thread.
     * @param seconds Elapsed time since the preceding simulation tick.
     * @return Number of fixed solver steps. Zero when the Scene has no active solver.
     */
    unsigned StepPhysics(float seconds);

    /**
     * @brief Enable diffuse screen tracing for Views of this scene. Pass std::nullopt to disable.
     */
    void SetScreenSpaceIndirectLight(std::optional<ScreenSpaceIndirectLightOptions> options);

    /**
     * @brief Enable contact AO for Views of this scene. Pass std::nullopt to disable.
     */
    void SetScreenSpaceAmbientOcclusion(std::optional<ScreenSpaceAmbientOcclusionOptions> options);

    /**
     * @brief Enable specular screen tracing for Views of this scene. Pass std::nullopt to disable.
     */
    void SetScreenSpaceReflections(std::optional<ScreenSpaceReflectionOptions> options);

    /**
     * @brief Set the requested geometry samples per pixel for SceneViews of this Scene.
     * @details Devices lower unsupported requests. Views that consume a depth texture use one
     * sample.
     * @param samples One to disable multisampling, or 2, 4 or 8 to request that many samples.
     * @throws std::invalid_argument If samples is outside the allowed values.
     */
    void SetMsaaSamples(unsigned samples);

    /**
     * @brief Return the requested sample count inherited by SceneViews.
     */
    [[nodiscard]] unsigned MsaaSamples() const noexcept {
        return msaa_samples_;
    }

    /**
     * @brief Request camera-jitter supersampling for each SceneView.
     * @param options Sample count and weighting. Set samples_ to one to disable it.
     */
    void SetSsaa(const SsaaOptions& options);

    /**
     * @brief Borrow the scene-wide supersampling policy.
     */
    [[nodiscard]] const SsaaOptions& Ssaa() const noexcept {
        return ssaa_;
    }

    /**
     * @brief Set the progressive AA controls inherited by every SceneView.
     * @param options Pass TaaOptions{} to accumulate or std::nullopt to clear the scene default.
     * @throws std::invalid_argument When the per-update sample count is invalid.
     */
    void SetTaa(std::optional<TaaOptions> options);

    /**
     * @brief Borrow this scene's optional temporal sampling policy.
     * @return Settings valid until the scene changes its policy.
     */
    [[nodiscard]] const std::optional<TaaOptions>& Taa() const noexcept {
        return taa_;
    }

    /**
     * @brief Configure render pixelation for the SceneViews that inherit this scene's settings.
     * @param options Low-resolution divisor and outline controls, or std::nullopt to disable it.
     * @throws std::invalid_argument If the sample divisor or edge gains are outside their range.
     */
    void SetRenderPixelated(std::optional<RenderPixelatedOptions> options);

    /**
     * @brief Borrow this scene's default render pixelation settings.
     * @return Controls valid until the scene changes its policy.
     */
    [[nodiscard]] const std::optional<RenderPixelatedOptions>& RenderPixelated() const noexcept {
        return render_pixelated_;
    }

    /**
     * @brief Replace the ordered post-processing stack. Pass an empty list to disable it.
     */
    void SetPostEffects(const std::vector<PostEffect>& effects) {
        effects_ = effects;
    }

    /**
     * @brief Borrow the default diffuse trace settings used by SceneViews.
     */
    [[nodiscard]] const auto& ScreenSpaceIndirectLight() const noexcept {
        return indirect_;
    }

    /**
     * @brief Borrow the default ambient occlusion settings used by SceneViews.
     */
    [[nodiscard]] const auto& ScreenSpaceAmbientOcclusion() const noexcept {
        return occlusion_;
    }

    /**
     * @brief Borrow the default specular trace settings used by SceneViews.
     */
    [[nodiscard]] const auto& ScreenSpaceReflections() const noexcept {
        return reflections_;
    }

    /**
     * @brief Borrow the ordered effects applied to each completed scene image before composition.
     */
    [[nodiscard]] std::span<const PostEffect> PostEffects() const noexcept {
        return effects_;
    }

    /**
     * @brief Optional linear clear color shared by Views of this scene, including refraction.
     */
    std::optional<Color> background_;

    /**
     * @brief Fog shared by Views of this scene. Assign Fog, FogExp2 or std::monostate{}.
     */
    std::variant<std::monostate, Fog, FogExp2> fog_;

    /**
     * @brief Optional environment shared by the scene's lit materials.
     * @details PBR uses diffuse and specular lighting. Lambert and Phong receive diffuse
     * irradiance when their material does not specify an environment cube.
     */
    std::shared_ptr<const Environment> environment_;

    /**
     * @brief Multiplier for diffuse irradiance and reflected radiance.
     */
    float environment_intensity_{1};

    /**
     * @brief Panorama rotation about world Y, in radians.
     */
    float environment_rotation_{};

    /**
     * @brief Project specular environment samples against the bounds of a captured room.
     * @param box World space bounds and capture position. Pass std::nullopt for distant sampling.
     * @throws std::invalid_argument If the bounds are nonfinite or do not contain the capture.
     */
    void SetEnvironmentBox(const std::optional<EnvironmentBox>& box);

    /**
     * @brief Borrow the current box used by all views of this Scene.
     * @return Projection settings valid until the next SetEnvironmentBox call.
     */
    [[nodiscard]] const std::optional<EnvironmentBox>& GetEnvironmentBox() const noexcept {
        return environment_box_;
    }

    /**
     * @brief Enable shadow passes for this scene. Each light and mesh opts in independently.
     */
    bool shadows_enabled_{};

    /**
     * @brief Include back faces of double-sided glass in the camera's transmission backdrop.
     * @details Disable to sample only opaque surfaces and skip the extra scene capture.
     */
    bool transmission_backfaces_enabled_{true};

    /**
     * @brief Width and height of each square shadow map in pixels. Use a power of two from 64 to
     * 2048.
     */
    unsigned shadow_map_size_{512};

private:

    /**
     * @brief Optional local projection for the scene's specular environment radiance.
     */
    std::optional<EnvironmentBox> environment_box_;

    /**
     * @brief World-space half-spaces used by every camera recording of this Scene.
     */
    std::vector<ClippingPlane> clipping_planes_;

    /**
     * @brief Default sample count for scene geometry. One uses the single-sample path.
     */
    unsigned msaa_samples_{1};

    /**
     * @brief Default scene supersampling controls with one render per frame.
     */
    SsaaOptions ssaa_{.samples_ = 1};

    /**
     * @brief Optional progressive sampling policy, with each View keeping a separate history.
     */
    std::optional<TaaOptions> taa_;

    /**
     * @brief Low-resolution geometry and outline policy inherited by the scene's Views.
     */
    std::optional<RenderPixelatedOptions> render_pixelated_;

    /**
     * @brief Default screen lighting inherited by SceneViews without a local override.
     */
    std::optional<ScreenSpaceIndirectLightOptions>    indirect_;
    std::optional<ScreenSpaceAmbientOcclusionOptions> occlusion_;
    std::optional<ScreenSpaceReflectionOptions>       reflections_;

    /**
     * @brief Default image-space post-processing applied before composition.
     */
    std::vector<PostEffect> effects_;

    /**
     * @brief Optional Bullet world with an incomplete type in the public Scene header.
     */
    std::shared_ptr<PhysicsWorld> physics_world_;

    /**
     * @brief Last authored-body revision reconciled with the current world.
     */
    std::uint64_t physics_synchronized_revision_{};
};

}  // namespace XOS::Nerion
#endif
