/**
 * @file scene-view.cc
 * @brief Validates controls for an independently rendered 3D view.
 */

#include "scene-view.h"
#include "../core/msaa-samples.h"
#include "../postprocess/pass/supersampling.h"
#include "../postprocess/pass/render-pixelated.h"
#include "../postprocess/screen-space-validation.h"
#include "../scene/scene.h"

#include <stdexcept>

namespace XOS::Nerion {

/**
 * @brief Validate and store the physical scale for the next paint.
 * @param scale Finite fraction in (0, 1], with one matching the arranged raster size.
 * @throws std::invalid_argument If the fraction is invalid.
 */
void SceneView::SetResolutionScale(float scale) {
    if (!(scale > 0 && scale <= 1)) {
        throw std::invalid_argument("SceneView resolution scale must be in (0, 1]");
    }
    resolution_scale_ = scale;
}

/**
 * @brief Override or inherit the Scene's multisampling request for this View.
 * @param samples Requested samples, or an empty value to inherit the Scene's request.
 * @throws std::invalid_argument If a supplied count is outside the allowed values.
 */
void SceneView::SetMsaaSamples(std::optional<unsigned> samples) {
    if (samples) {
        Detail::ValidateMsaaSamples(*samples);
    }
    msaa_samples_ = samples;
}

/** @brief Return the local request or use the Scene's configured default. */
unsigned SceneView::MsaaSamples() const noexcept {
    return msaa_samples_.value_or(scene_->MsaaSamples());
}

/**
 * @brief Store the local supersampling policy when it has a supported jitter pattern.
 * @param options Explicit View settings, or empty to inherit.
 */
void SceneView::SetSsaa(std::optional<SsaaOptions> options) {
    if (options) {
        Detail::ValidateSceneSamples(options->samples_);
    }
    ssaa_ = options;
}

/**
 * @brief Resolve the local supersampling policy against the borrowed Scene.
 * @return Settings valid until the View or Scene changes its policy.
 */
const SsaaOptions& SceneView::Ssaa() const noexcept {
    return ssaa_ ? *ssaa_ : scene_->Ssaa();
}

/**
 * @brief Change the effective TAA policy without changing the currently published View.
 * @param options Local policy, or empty to inherit the Scene's policy.
 * @throws std::invalid_argument When the per-update sample count is invalid.
 */
void SceneView::SetTaa(std::optional<TaaOptions> options) {
    if (options) {
        Detail::ValidateSceneSamples(options->samples_per_frame_);
    }
    taa_ = options;
}

/**
 * @brief Resolve the View's override against the optional Scene default.
 * @return Borrowed controls valid until either policy changes.
 */
const std::optional<TaaOptions>& SceneView::Taa() const noexcept {
    return taa_ ? taa_ : scene_->Taa();
}

/**
 * @brief Invalidate every renderer's accumulation for this static shot on the next paint.
 */
void SceneView::ResetTaa() noexcept {
    ++taa_revision_;
}

/**
 * @brief Change the low-resolution geometry policy on the next update.
 * @param options Outline controls, or empty to disable the scene's default for this View.
 */
void SceneView::SetRenderPixelated(std::optional<RenderPixelatedOptions> options) {
    Detail::ValidateRenderPixelated(options);
    render_pixelated_.emplace(options);
}

/**
 * @brief Use an explicit View policy when present, including an explicit opt-out.
 * @return Effective render pixelation controls.
 */
const std::optional<RenderPixelatedOptions>& SceneView::RenderPixelated() const noexcept {
    return render_pixelated_ ? *render_pixelated_ : scene_->RenderPixelated();
}

/**
 * @brief Enable opaque reflections for this view on a supported backend.
 * @param options Trace controls, or std::nullopt to turn the effect off.
 * @throws std::invalid_argument If distance or thickness is invalid or strength is outside [0,
 * 1].
 */
void SceneView::SetScreenSpaceReflections(std::optional<ScreenSpaceReflectionOptions> options) {
    Detail::Validate(options);
    reflections_.emplace(options);
}

/**
 * @brief Trace one diffuse light bounce from opaque surfaces visible to this view.
 * @param options Pass default-constructed options to enable or std::nullopt to disable.
 * @throws std::invalid_argument If range or thickness is nonpositive or strength is negative.
 * @see Isolated::SupportsScreenSpaceIndirectLight
 */
void SceneView::SetScreenSpaceIndirectLight(
    std::optional<ScreenSpaceIndirectLightOptions> options) {
    Detail::Validate(options);
    indirect_.emplace(options);
}

/**
 * @brief Override inherited contact AO. Pass std::nullopt to disable it on this View.
 * @param options Contact occlusion settings, or an empty value to disable the effect.
 */
void SceneView::SetScreenSpaceAmbientOcclusion(
    std::optional<ScreenSpaceAmbientOcclusionOptions> options) {
    Detail::Validate(options);
    occlusion_.emplace(options);
}

/**
 * @brief Access this view's reflection controls. Reflections are disabled by default.
 * @return Borrowed reflection options, empty when the view has no effective reflection pass.
 */
const std::optional<ScreenSpaceReflectionOptions>& SceneView::ScreenSpaceReflections()
    const noexcept {
    return reflections_ ? *reflections_ : GetScene().ScreenSpaceReflections();
}

/**
 * @brief Access this view's indirect light controls. The effect is disabled by default.
 * @return Borrowed indirect light options, empty when the effect is disabled.
 */
const std::optional<ScreenSpaceIndirectLightOptions>& SceneView::ScreenSpaceIndirectLight()
    const noexcept {
    return indirect_ ? *indirect_ : GetScene().ScreenSpaceIndirectLight();
}

/**
 * @brief Access the effective contact occlusion settings for this camera.
 * @return Borrowed effective contact occlusion options for this view.
 */
const std::optional<ScreenSpaceAmbientOcclusionOptions>& SceneView::ScreenSpaceAmbientOcclusion()
    const noexcept {
    return occlusion_ ? *occlusion_ : GetScene().ScreenSpaceAmbientOcclusion();
}

/**
 * @brief Use the scene's effect stack unless this View has its own.
 * @return Borrowed span of the view's effective effect stack.
 */
std::span<const PostEffect> SceneView::PostEffects() const noexcept {
    return HasPostEffectsOverride() ? View::PostEffects() : GetScene().PostEffects();
}

}  // namespace XOS::Nerion
