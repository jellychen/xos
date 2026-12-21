/**
 * @file scene-view.h
 * @brief Paints a 3D scene with a particular camera, using the View aspect when appropriate.
 */

#ifndef NXR_RENDER_VIEW_SCENE_VIEW_H
#define NXR_RENDER_VIEW_SCENE_VIEW_H

#include "../postprocess/screen-space-indirect-light-options.h"
#include "../postprocess/screen-space-ambient-occlusion-options.h"
#include "../postprocess/screen-space-reflection-options.h"
#include "../postprocess/ssaa-options.h"
#include "../postprocess/render-pixelated-options.h"
#include "../postprocess/taa-options.h"
#include "view.h"

#include <cstdint>
#include <memory>
#include <optional>

namespace XOS::Nerion {

class Isolated;
class MeshMaterial;
class Camera;
class Scene;

namespace Detail {
class Compositor;
}

/**
 * @brief Paints a 3D scene with a particular camera and a viewport-derived aspect ratio.
 * @details Pass shared handles for a View retained in the tree. The reference overload is
 *          available when the caller manages both lifetimes. Reassign or destroy a moved-from View.
 */
class SceneView final : public View {
public:

    /**
     * @brief Borrow a scene and camera that remain alive while the view is in use.
     * @param scene Borrowed object tree.
     * @param camera Borrowed camera used to render the scene.
     */
    SceneView(const Scene& scene, const XOS::Nerion::Camera& camera) noexcept;

    /**
     * @brief Keep a scene and camera alive for as long as this View uses them.
     * @param scene Shared scene, which can be used by other Views.
     * @param camera Shared camera used to render the scene.
     * @throws std::invalid_argument If either handle is empty.
     */
    SceneView(
        const std::shared_ptr<const Scene>&               scene,
        const std::shared_ptr<const XOS::Nerion::Camera>& camera);

    /**
     * @brief Reject a temporary scene because the view retains a reference.
     */
    SceneView(const Scene&&, const XOS::Nerion::Camera&) = delete;

    /**
     * @brief Reject a temporary camera because the view retains a reference.
     */
    SceneView(const Scene&, const XOS::Nerion::Camera&&) = delete;

    /**
     * @brief Access the scene painted by this view.
     */
    [[nodiscard]] const Scene& GetScene() const noexcept {
        return *scene_;
    }

    /**
     * @brief Access the camera used by this view.
     */
    [[nodiscard]] const XOS::Nerion::Camera& Camera() const noexcept {
        return *camera_;
    }

    /**
     * @brief Show linear opaque scene depth on a supported backend.
     * @details The near plane is black and the far plane and uncovered pixels are white.
     * This uses the depth attachment that screen-space effects consume.
     */
    void SetDepthVisualization(bool enabled) noexcept {
        visualize_depth_ = enabled;
    }

    /**
     * @brief Return whether this View outputs its opaque depth instead of shaded color.
     */
    [[nodiscard]] bool VisualizesDepth() const noexcept {
        return visualize_depth_;
    }

    /**
     * @brief Set the next paint's raster resolution relative to this View's arranged size.
     * @param scale Finite fraction in (0, 1]. Use one to restore full resolution.
     * @details Layout, composition and other Views are kept at their original sizes.
     * @throws std::invalid_argument If the scale falls outside the supported range.
     */
    void SetResolutionScale(float scale);

    /**
     * @brief Return the raster scale requested for the next scene paint.
     * @return One for native resolution, or a fraction for reduced-resolution rendering.
     */
    [[nodiscard]] float ResolutionScale() const noexcept {
        return resolution_scale_;
    }

    /**
     * @brief Override or inherit the Scene's multisampling request.
     * @param samples One to disable, 2, 4 or 8 to request samples, or std::nullopt to inherit.
     * @throws std::invalid_argument If a supplied count is outside the allowed values.
     */
    void SetMsaaSamples(std::optional<unsigned> samples);

    /**
     * @brief Return the request before checking device capabilities or depth requirements.
     */
    [[nodiscard]] unsigned MsaaSamples() const noexcept;

    /**
     * @brief Override this camera's supersampling. Pass std::nullopt to inherit.
     * @param options Sample count and weighting, with one sample disabling supersampling.
     */
    void SetSsaa(std::optional<SsaaOptions> options);

    /**
     * @brief Return the effective supersampling controls for this View.
     */
    [[nodiscard]] const SsaaOptions& Ssaa() const noexcept;

    /**
     * @brief Override temporal sampling for this View. Pass std::nullopt to inherit.
     * @param options Controls for a static shot, or empty to use the scene's policy.
     * @throws std::invalid_argument When the per-update sample count is invalid.
     * @see ResetTaa
     */
    void SetTaa(std::optional<TaaOptions> options);

    /**
     * @brief Borrow the effective temporal sampling controls for this View.
     * @return Settings valid until the View or Scene changes its policy.
     */
    [[nodiscard]] const std::optional<TaaOptions>& Taa() const noexcept;

    /**
     * @brief Restart progressive sampling on the next paint.
     * @details Call after changing the geometry, animation pose, materials or lights of a static
     * shot. The currently published View image remains available for composition.
     */
    void ResetTaa() noexcept;

    /**
     * @brief Configure low-resolution scene rendering before the image effect stack.
     * @param options Outline controls and divisor, or std::nullopt to disable it on this View.
     * @throws std::invalid_argument If the sample divisor or edge gains are outside their range.
     */
    void SetRenderPixelated(std::optional<RenderPixelatedOptions> options);

    /**
     * @brief Borrow the local pixelation override or inherited scene controls.
     * @return Controls valid until the View or Scene changes its settings.
     */
    [[nodiscard]] const std::optional<RenderPixelatedOptions>& RenderPixelated() const noexcept;

    /**
     * @brief Override filtering of a directional light with a nonzero angular radius.
     * @param enabled True uses a stable disk, false uses the ordinary filter, empty inherits.
     */
    void SetHighQualityShadows(std::optional<bool> enabled) noexcept;

    /**
     * @brief Resolve the direct-shadow filter independently of the View's screen-space effects.
     * @return The override when set, otherwise whether the Scene selects high quality.
     */
    [[nodiscard]] bool HighQualityShadows() const noexcept;

    /**
     * @brief Enable opaque reflections for this view on a supported backend.
     * @param options Trace controls, or std::nullopt to turn the effect off.
     * @throws std::invalid_argument If distance or thickness is invalid or strength is outside [0,
     * 1].
     */
    void SetScreenSpaceReflections(std::optional<ScreenSpaceReflectionOptions> options);

    /**
     * @brief Access this view's reflection controls. Reflections are disabled by default.
     */
    [[nodiscard]] const std::optional<ScreenSpaceReflectionOptions>& ScreenSpaceReflections()
        const noexcept;

    /**
     * @brief Trace one diffuse light bounce from opaque surfaces visible to this view.
     * @param options Pass default-constructed options to enable or std::nullopt to disable.
     * @throws std::invalid_argument If range or thickness is nonpositive or strength is negative.
     * @see Isolated::SupportsScreenSpaceIndirectLight
     */
    void SetScreenSpaceIndirectLight(std::optional<ScreenSpaceIndirectLightOptions> options);

    /**
     * @brief Access this view's indirect light controls. The effect is disabled by default.
     */
    [[nodiscard]] const std::optional<ScreenSpaceIndirectLightOptions>& ScreenSpaceIndirectLight()
        const noexcept;

    /**
     * @brief Override inherited contact AO. Pass std::nullopt to disable it on this View.
     */
    void SetScreenSpaceAmbientOcclusion(std::optional<ScreenSpaceAmbientOcclusionOptions> options);

    /**
     * @brief Access the effective contact occlusion settings for this camera.
     */
    [[nodiscard]] const std::optional<ScreenSpaceAmbientOcclusionOptions>&
    ScreenSpaceAmbientOcclusion() const noexcept;

    /**
     * @brief Borrow the active local stack, or the scene default when no override is set.
     * @return An empty span when the Scene or this View disables the stack.
     */
    [[nodiscard]] std::span<const PostEffect> PostEffects() const noexcept override;

private:

    friend class Isolated;
    friend class ViewportRenderer;
    friend class Detail::Compositor;

    /**
     * @brief Optional workbench surface used only while drawing this view.
     */
    std::shared_ptr<const MeshMaterial> workbench_material_;

    /**
     * @brief Refresh the borrowed inputs of the renderer's reusable single-scene View.
     * @param scene Scene borrowed for the current frame.
     * @param camera Camera borrowed for the current frame.
     */
    void Bind(const Scene& scene, const XOS::Nerion::Camera& camera) noexcept {
        // Aliases of empty owners carry the input pointers without a deleter or reference count.
        scene_  = std::shared_ptr<const Scene>{std::shared_ptr<const Scene>{}, &scene};
        camera_ = std::shared_ptr<const XOS::Nerion::Camera>{
            std::shared_ptr<const XOS::Nerion::Camera>{}, &camera};
    }

    /**
     * @brief Scene input. The reference overload uses an alias with no ownership.
     */
    std::shared_ptr<const Scene> scene_;

    /**
     * @brief Camera input. The reference overload uses an alias with no ownership.
     */
    std::shared_ptr<const XOS::Nerion::Camera> camera_;

    /**
     * @brief Whether to sample the GPU depth attachment into this View's color image.
     */
    bool visualize_depth_{};

    /**
     * @brief Relative physical render resolution, independent of the arranged bounds.
     */
    float resolution_scale_{1};

    /**
     * @brief Local sample count. An empty value uses the Scene's request.
     */
    std::optional<unsigned> msaa_samples_;

    /**
     * @brief Local supersampling override, or empty to use the Scene policy.
     */
    std::optional<SsaaOptions> ssaa_;

    /**
     * @brief Local temporal sampling policy, or empty to use the Scene's policy.
     */
    std::optional<TaaOptions> taa_;

    /**
     * @brief Revision used to invalidate this View's accumulation on every renderer.
     */
    std::uint64_t taa_revision_{};

    /**
     * @brief Explicit low-resolution render policy, which can override an enabled Scene default.
     */
    std::optional<std::optional<RenderPixelatedOptions>> render_pixelated_;

    /**
     * @brief Camera-specific penumbra filter, or empty to follow the Scene's quality preset.
     */
    std::optional<bool> high_quality_shadows_;

    /**
     * @brief Local reflection override. An empty inner optional disables the inherited effect.
     */
    std::optional<std::optional<ScreenSpaceReflectionOptions>> reflections_;

    /**
     * @brief Local override for diffuse screen-space illumination.
     */
    std::optional<std::optional<ScreenSpaceIndirectLightOptions>> indirect_;

    /**
     * @brief Local override for contact ambient occlusion.
     */
    std::optional<std::optional<ScreenSpaceAmbientOcclusionOptions>> occlusion_;
};

}  // namespace XOS::Nerion
#endif
