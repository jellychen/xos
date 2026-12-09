/**
 * @file scene-effects.cc
 * @brief Sets scene-wide rendering effects inherited by each of its views.
 */

#include "scene.h"
#include "material/surface.h"
#include "../core/msaa-samples.h"
#include "../postprocess/pass/supersampling.h"
#include "../postprocess/pass/render-pixelated.h"
#include "../postprocess/screen-space-validation.h"

namespace XOS::Nerion {

/**
 * @brief Publish a copied material for future camera draws.
 * @param material Surface to copy into the Scene's override.
 */
void Scene::SetOverrideMaterial(const MeshMaterial& material) {
    override_material_ = std::make_shared<const MeshMaterial>(material);
}

/**
 * @brief Share the authored override handle with other scenes or the application.
 * @param material Shared material, or empty to clear the override.
 */
void Scene::SetOverrideMaterial(const std::shared_ptr<const MeshMaterial>& material) noexcept {
    override_material_ = material;
}

/**
 * @brief Restore each object's authored camera shading.
 */
void Scene::ClearOverrideMaterial() noexcept {
    override_material_.reset();
}

/**
 * @brief Validate and copy clipping equations without changing the current state on failure.
 * @param planes Inward world-space half-spaces to apply to each camera draw.
 * @throws std::invalid_argument For invalid coefficients or more planes than the shader supports.
 */
void Scene::SetClippingPlanes(std::span<const ClippingPlane> planes) {
    if (planes.empty()) {
        clipping_planes_.clear();
        return;
    }
    Detail::ValidateClippingPlanes(planes);
    clipping_planes_ = std::vector<ClippingPlane>(planes.begin(), planes.end());
}

/**
 * @brief Set the multisampling request inherited by this Scene's Views.
 * @param samples Requested samples from the set 1, 2, 4 and 8.
 * @throws std::invalid_argument If samples is outside the allowed values.
 */
void Scene::SetMsaaSamples(unsigned samples) {
    Detail::ValidateMsaaSamples(samples);
    msaa_samples_ = samples;
}

/**
 * @brief Validate and store the scene-wide supersampling policy.
 * @param options Sample count and weighting to inherit.
 */
void Scene::SetSsaa(const SsaaOptions& options) {
    Detail::ValidateSceneSamples(options.samples_);
    ssaa_ = options;
}

/**
 * @brief Validate the sample interval before publishing the scene's temporal sampling policy.
 * @param options Optional controls inherited by SceneViews.
 * @throws std::invalid_argument When the per-update sample count is invalid.
 */
void Scene::SetTaa(std::optional<TaaOptions> options) {
    if (options) {
        Detail::ValidateSceneSamples(options->samples_per_frame_);
    }
    taa_ = options;
}

/**
 * @brief Validate and publish a once-per-scene default for pixelated SceneViews.
 * @param options Outline controls, or empty to return to ordinary rendering.
 */
void Scene::SetRenderPixelated(std::optional<RenderPixelatedOptions> options) {
    Detail::ValidateRenderPixelated(options);
    render_pixelated_ = options;
}

/**
 * @brief Enable diffuse screen tracing for Views of this scene. Pass std::nullopt to disable.
 * @param options Diffuse screen tracing settings, or an empty value to disable the effect.
 */
void Scene::SetScreenSpaceIndirectLight(std::optional<ScreenSpaceIndirectLightOptions> options) {
    Detail::Validate(options);
    indirect_ = options;
}

/**
 * @brief Enable contact AO for Views of this scene. Pass std::nullopt to disable.
 * @param options Contact occlusion settings, or an empty value to disable the effect.
 */
void Scene::SetScreenSpaceAmbientOcclusion(
    std::optional<ScreenSpaceAmbientOcclusionOptions> options) {
    Detail::Validate(options);
    occlusion_ = options;
}

/**
 * @brief Enable specular screen tracing for Views of this scene. Pass std::nullopt to disable.
 * @param options Reflection tracing settings, or an empty value to disable the effect.
 */
void Scene::SetScreenSpaceReflections(std::optional<ScreenSpaceReflectionOptions> options) {
    Detail::Validate(options);
    reflections_ = options;
}

}  // namespace XOS::Nerion
