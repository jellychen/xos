/**
 * @file scene-effects.cc
 * @brief Sets scene-wide rendering effects inherited by each of its views.
 */

#include "scene.h"
#include "material/surface.h"
#include "../core/msaa-samples.h"
#include "../postprocess/effect-validation.h"
#include "../postprocess/screen-space-validation.h"

namespace XOS::Nerion {

namespace {

/**
 * @brief Extend diffuse transport to ten world units and refine relays before the final bounce.
 * @details The same bounded number of rays can then reach emitters beyond a near contact,
 * including light reflected onto the foreground of a room.
 */
constexpr auto kHighQualityIndirect = ScreenSpaceIndirectLightOptions{
    .max_distance_                 = 10.0f,
    .history_weight_               = 0.85f,
    .half_resolution_sample_limit_ = 512u * 512u,
    .world_diffuse_bounces_        = 2,
    .refine_world_diffuse_patches_ = true,
    .screen_diffuse_multibounce_   = true};

/**
 * @brief Resolve close contacts at half resolution with a small normal-axis depth bias.
 */
constexpr auto kHighQualityOcclusion = ScreenSpaceAmbientOcclusionOptions{
    .bias_               = 0.002f,
    .downsample_         = 2,
    .horizon_visibility_ = true};

/**
 * @brief Spend more samples per reflection ray and reconstruct full-resolution edges separately.
 */
constexpr auto kHighQualityReflections = ScreenSpaceReflectionOptions{
    .max_steps_                   = 48,
    .downsample_                  = 2,
    .history_weight_              = 0.86f,
    .prefilter_rough_reflections_ = true,
    .world_space_emitters_        = true,
    .world_space_lit_surfaces_    = true};

/**
 * @brief Borrow an explicit setting or a shared immutable preset for this effect.
 * @param settings Scene setting; an engaged empty value requests a bypass.
 * @param highQuality Whether to supply a preset when no explicit setting was authored.
 * @tparam preset Screen-lighting controls stored for the enabled case.
 * @tparam Options Type of the selected screen-lighting controls.
 * @return Options valid until the explicit setting changes, or static preset options.
 */
template <const auto& preset, typename Options>
[[nodiscard]] const std::optional<Options>& ResolveScreenLighting(
    const std::optional<std::optional<Options>>& settings,
    bool                                         highQuality) noexcept {
    // Share defaults across Scenes so switching modes never allocates or copies settings.
    static constexpr std::optional<Options> kEnabled{preset};
    static constexpr std::optional<Options> kDisabled;
    if (settings) {
        return *settings;
    }
    return highQuality ? kEnabled : kDisabled;
}

}  // namespace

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
 * @brief Clear authored overrides so the Scene uses its currently selected quality defaults.
 */
void Scene::ResetScreenSpaceLighting() noexcept {
    indirect_.reset();
    occlusion_.reset();
    reflections_.reset();
}

/**
 * @brief Set a diffuse trace override that takes precedence over the quality preset.
 * @param options Diffuse screen tracing settings, or an empty value to disable the effect.
 */
void Scene::SetScreenSpaceIndirectLight(std::optional<ScreenSpaceIndirectLightOptions> options) {
    Detail::Validate(options);
    indirect_.emplace(options);
}

/**
 * @brief Set a contact occlusion override that takes precedence over the quality preset.
 * @param options Contact occlusion settings, or an empty value to disable the effect.
 */
void Scene::SetScreenSpaceAmbientOcclusion(
    std::optional<ScreenSpaceAmbientOcclusionOptions> options) {
    Detail::Validate(options);
    occlusion_.emplace(options);
}

/**
 * @brief Set a specular trace override that takes precedence over the quality preset.
 * @param options Reflection tracing settings, or an empty value to disable the effect.
 */
void Scene::SetScreenSpaceReflections(std::optional<ScreenSpaceReflectionOptions> options) {
    Detail::Validate(options);
    reflections_.emplace(options);
}

/**
 * @brief Resolve the diffuse options inherited by SceneViews.
 * @return Borrowed Scene override or preset controls, empty when disabled.
 */
const std::optional<ScreenSpaceIndirectLightOptions>& Scene::ScreenSpaceIndirectLight()
    const noexcept {
    return ResolveScreenLighting<kHighQualityIndirect>(indirect_, IsHighQualityRenderingEnabled());
}

/**
 * @brief Resolve the contact occlusion options inherited by SceneViews.
 * @return Borrowed Scene override or preset controls, empty when disabled.
 */
const std::optional<ScreenSpaceAmbientOcclusionOptions>& Scene::ScreenSpaceAmbientOcclusion()
    const noexcept {
    return ResolveScreenLighting<kHighQualityOcclusion>(
        occlusion_, IsHighQualityRenderingEnabled());
}

/**
 * @brief Resolve the specular options inherited by SceneViews.
 * @return Borrowed Scene override or preset controls, empty when disabled.
 */
const std::optional<ScreenSpaceReflectionOptions>& Scene::ScreenSpaceReflections() const noexcept {
    return ResolveScreenLighting<kHighQualityReflections>(
        reflections_, IsHighQualityRenderingEnabled());
}

}  // namespace XOS::Nerion
