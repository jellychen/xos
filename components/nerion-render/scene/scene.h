/**
 * @file scene.h
 * @brief Root of a 3D scene. Add shared Object3D children and render it with a camera.
 */

#ifndef NXR_RENDER_SCENE_SCENE_H
#define NXR_RENDER_SCENE_SCENE_H

#include "../core/color.h"
#include "../core/vec3.h"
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
#include "render-quality.h"
#include "ibl/environment-box.h"
#include "ibl/environment.h"
#include "ibl/world-lighting.h"
#include "ibl/panorama-rotation.h"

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
     * @brief Override the camera material for meshes, native lines, and sprites in this Scene.
     * @param material Surface snapshot copied for future camera submissions.
     * @details Objects with allow_override_ disabled keep their own material. Shadow depth uses
     * the caster's own surface.
     */
    void SetOverrideMaterial(const MeshMaterial& material);

    /**
     * @brief Retain a shared camera material, or restore authored shading with an empty handle.
     * @param material Shared surface to read during scene recording.
     */
    void SetOverrideMaterial(const std::shared_ptr<const MeshMaterial>& material) noexcept;

    /**
     * @brief Restore the camera materials authored on the scene nodes.
     */
    void ClearOverrideMaterial() noexcept;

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
     * @brief Select the default rendering quality of this Scene on the next View update.
     * @param quality NORMAL for the base pipeline, or HIGH for enhanced indirect lighting.
     * @details Defaults to NORMAL. Explicit Scene and View effect options take precedence.
     */
    void SetRenderQuality(RenderQuality quality) noexcept {
        render_quality_ = quality;
    }

    /**
     * @brief Read the preset selected for this Scene.
     * @return Scene quality independent of individual effect overrides and device capabilities.
     */
    [[nodiscard]] RenderQuality GetRenderQuality() const noexcept {
        return render_quality_;
    }

    /**
     * @brief Apply the high-quality screen-lighting preset to this Scene's Views.
     * @param enabled True to supply defaults for GI, ambient occlusion and reflections.
     * @details Defaults to off. Explicit Scene and View options still take precedence. The
     * renderer uses the preset on backends with screen-lighting support.
     */
    void SetHighQualityRendering(bool enabled = true) noexcept {
        SetRenderQuality(enabled ? RenderQuality::HIGH : RenderQuality::NORMAL);
    }

    /**
     * @brief Check whether the Scene requests high-quality rendering defaults.
     * @return True when the preset is enabled, independent of individual effect overrides.
     */
    [[nodiscard]] bool IsHighQualityRenderingEnabled() const noexcept {
        return GetRenderQuality() == RenderQuality::HIGH;
    }

    /**
     * @brief Clear the Scene's three explicit settings so they follow the active preset again.
     * @details Per-View overrides still apply.
     */
    void ResetScreenSpaceLighting() noexcept;

    /**
     * @brief Set the Scene's override for diffuse screen tracing.
     * @param options Trace controls, or std::nullopt to disable even with the preset active.
     */
    void SetScreenSpaceIndirectLight(std::optional<ScreenSpaceIndirectLightOptions> options);

    /**
     * @brief Set the Scene's override for contact ambient occlusion.
     * @param options Occlusion controls, or std::nullopt to disable even with the preset active.
     */
    void SetScreenSpaceAmbientOcclusion(std::optional<ScreenSpaceAmbientOcclusionOptions> options);

    /**
     * @brief Set the Scene's override for specular screen tracing.
     * @param options Reflection controls, or std::nullopt to disable even with the preset active.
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
     * @brief Mirror the four-sample coverage pattern along the framebuffer Y axis.
     * @details Use with SetMsaaSamples(4) to match bottom-up rasterization in linear or display
     * color. GLES already uses that orientation. Top-down backends use programmable
     * sample positions or a supported reflected raster path, falling back to native samples.
     * Compatible private display canvases use a floating-point resolve for consistent
     * byte rounding. This can add a fullscreen GPU pass and store four color samples.
     * Private single-sample unlit line exports also match bottom-up boundary ties
     * by reversing rows during the existing image copy.
     */
    bool mirrored_msaa_{};

    /**
     * @brief Prefer floating-point reverse depth for distant, closely spaced surfaces.
     * @details Enable on a standalone single-sample perspective scene with basic
     * triangles. Views with lighting shaders, depth consumers, clipping, fog or
     * polygon offsets keep ordinary depth for the entire pass. Material comparisons
     * retain their meaning in both modes.
     */
    bool prefer_reversed_depth_{};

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
     * @brief Replace the ordered post-processing stack inherited by SceneViews.
     * @param effects Effects in execution order. Pass an empty list to clear the stack.
     */
    void SetPostEffects(const std::vector<PostEffect>& effects) {
        effects_               = effects;
        automatic_edge_filter_ = false;
    }

    /**
     * @brief Borrow the effective Scene default for diffuse screen tracing.
     * @return Options after applying preset and Scene overrides, or an empty value when disabled.
     */
    [[nodiscard]] const std::optional<ScreenSpaceIndirectLightOptions>& ScreenSpaceIndirectLight()
        const noexcept;

    /**
     * @brief Borrow the effective Scene default for contact ambient occlusion.
     * @return Options after applying preset and Scene overrides, or an empty value when disabled.
     */
    [[nodiscard]] const std::optional<ScreenSpaceAmbientOcclusionOptions>&
    ScreenSpaceAmbientOcclusion() const noexcept;

    /**
     * @brief Borrow the effective Scene default for specular screen tracing.
     * @return Options after applying preset and Scene overrides, or an empty value when disabled.
     */
    [[nodiscard]] const std::optional<ScreenSpaceReflectionOptions>& ScreenSpaceReflections()
        const noexcept;

    /**
     * @brief Borrow the effective default effects until the next stack edit.
     * @return An empty span while scene post effects are disabled.
     */
    [[nodiscard]] std::span<const PostEffect> PostEffects() const noexcept {
        return post_effects_enabled_ ? std::span<const PostEffect>{effects_}
                                     : std::span<const PostEffect>{};
    }

    /**
     * @brief Optional linear clear color shared by Views of this scene, including refraction.
     */
    std::optional<Color> background_;

    /**
     * @brief Apply both fields of a published world without changing exposure or rotation.
     * @param world Retained sky and lighting, or an empty pair to restore the clear color.
     * @return This scene for further edits.
     */
    Scene& SetWorld(const WorldLighting& world) noexcept {
        background_environment_ = world.background_;
        environment_            = world.lighting_;
        return *this;
    }

    /**
     * @brief Draw this HDR environment behind the Scene, independently of its lighting.
     * @details Assign an Environment loaded by Environment::LoadHdr. Clear the pointer to
     * show background_ again. The clear color is also used before a live capture is ready.
     * Environment::Resolution::DETAILED_SKY keeps more panorama detail when supported.
     * @code
     * scene.environment_ = Environment::LoadHdr("studio.hdr");
     * scene.background_environment_ = scene.environment_;
     * @endcode
     */
    std::shared_ptr<const Environment> background_environment_;

    /**
     * @brief Scale the visible sky radiance before output tone mapping.
     */
    float background_intensity_{1};

    /**
     * @brief Resolve a uniform sky as an opaque linear clear without sampling a cube.
     * @return Constant sky scaled by visible intensity, or the scene's optional clear color.
     */
    [[nodiscard]] std::optional<Color> BackgroundColor() const noexcept {
        if (background_environment_ && background_environment_->UniformRadiance()) {
            const auto rgb = *background_environment_->UniformRadiance() *
                             (background_intensity_ > 0.f ? background_intensity_ : 0.f);
            return Color{rgb.x, rgb.y, rgb.z, 1.f};
        }
        return background_;
    }

    /**
     * @brief Sample the visible environment at this perceptual roughness in [0, 1].
     * @details Zero uses the sharp sky. Positive values reuse the prefiltered lighting atlas
     * without changing the light received by scene geometry.
     */
    float background_blurriness_{};

    /**
     * @brief Independent visible sky orientation. Edit x_, y_ and z_ in radians or call Set().
     * @details Assigning a scalar changes only yaw. Assign {} to restore the identity and XYZ.
     */
    PanoramaRotation background_rotation_{};

    /**
     * @brief Set the visible sky orientation without changing the other panorama.
     * @param angles Euler angles and order. A Vec3 uses XYZ and {} resets all axes.
     */
    void SetBackgroundRotation(const PanoramaRotation& angles) noexcept {
        background_rotation_ = angles;
    }

    /**
     * @brief Read the visible sky orientation, including any direct edits.
     * @return Independent copy of the angles and their order.
     */
    [[nodiscard]] PanoramaRotation BackgroundRotation() const noexcept {
        return background_rotation_;
    }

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
     * @brief Path radius for Ambient Occlusion nodes with an unlinked zero distance.
     * @details Nonpositive values disable this inherited query without changing explicit radii.
     */
    float ambient_occlusion_distance_{10.f};

    /**
     * @brief Allow concentrated HDR sources to cast soft shadows in high quality mode.
     * @details Set false to keep the full prefiltered sky without extra shadow tiles.
     * Scene and mesh shadow flags still apply. Live and box-projected probes are excluded.
     */
    bool environment_shadows_enabled_{true};

    /**
     * @brief Independent lighting orientation. Edit x_, y_ and z_ in radians or call Set().
     * @details Assigning a scalar changes only yaw. Assign {} to restore the identity and XYZ.
     */
    PanoramaRotation environment_rotation_{};

    /**
     * @brief Set the lighting orientation without changing the other panorama.
     * @param angles Euler angles and order. A Vec3 uses XYZ and {} resets all axes.
     */
    void SetEnvironmentRotation(const PanoramaRotation& angles) noexcept {
        environment_rotation_ = angles;
    }

    /**
     * @brief Read the lighting orientation, including any direct edits.
     * @return Independent copy of the angles and their order.
     */
    [[nodiscard]] PanoramaRotation EnvironmentRotation() const noexcept {
        return environment_rotation_;
    }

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
     * @brief Include attenuation from each real-time volume to its direct lights.
     * @details Uses the same local bounds as the view ray. Other shadow casters
     * are not sampled by this approximation. Trace visibility is always integrated.
     */
    bool volume_shadows_enabled_{};

    /**
     * @brief Run image effects for Views of this scene, including per-View stack overrides.
     * @details Set false to bypass these stacks and retain their parameters. Screen-space
     * lighting, automatic object contours and geometry sampling have separate controls.
     */
    bool post_effects_enabled_{true};

    /**
     * @brief Apply one edge filter to opaque high-quality Views without another AA policy.
     * @details Set false for raw coverage. Assigning a Scene stack disables this default,
     * including an explicitly empty stack. Set true to restore it after clearing the stack.
     */
    bool automatic_edge_filter_{true};

    /**
     * @brief Enable the automatic Object3D Sobel contours in this scene.
     * @details Set false to skip selection, mask rendering and composition, even when objects
     * have an outline configured. The next render uses this setting.
     */
    bool object_outlines_enabled_{true};

    /**
     * @brief Select the one screen-space AA effect that follows object contours.
     * @details This setting takes effect only when a visible object produces an outline.
     */
    OutlineAntialiasing object_outline_antialiasing_{OutlineAntialiasing::AUTO};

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
     * @brief Quality preset inherited by this Scene's Views.
     */
    RenderQuality render_quality_{RenderQuality::NORMAL};

    /**
     * @brief Scene overrides for diffuse tracing, ambient occlusion and specular tracing.
     * @details An absent override follows the preset. An engaged override with no options
     * explicitly disables its effect.
     */
    std::optional<std::optional<ScreenSpaceIndirectLightOptions>>    indirect_;
    std::optional<std::optional<ScreenSpaceAmbientOcclusionOptions>> occlusion_;
    std::optional<std::optional<ScreenSpaceReflectionOptions>>       reflections_;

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
