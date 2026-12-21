/**
 * @file effect-validation.h
 * @brief Check scene and view controls independently of frame submission.
 */

#ifndef NXR_RENDER_POSTPROCESS_EFFECT_VALIDATION_H
#define NXR_RENDER_POSTPROCESS_EFFECT_VALIDATION_H

#include "render-pixelated-options.h"

#include <optional>

namespace XOS::Nerion {

struct GtaoOptions;
struct OutlineOptions;
struct SaoOptions;
struct SsaoOptions;
struct SsrOptions;

namespace Detail {

/**
 * @brief Validate the finite distances, weights and kernel sizes used by GTAO.
 * @param options User-supplied gather and filter configuration.
 * @throws std::invalid_argument If a parameter lies outside its supported range.
 */
void ValidateGtao(const GtaoOptions& options);

/**
 * @brief Check the SAO sample range, spiral and blur controls.
 * @param options User-provided settings.
 * @throws std::invalid_argument If a value is outside the supported range.
 */
void ValidateSao(const SaoOptions& options);

/**
 * @brief Validate the SSAO controls before scheduling any renderer resources.
 * @param options User controls for the Three.js-style pass.
 * @throws std::invalid_argument If a control falls outside the supported range.
 */
void ValidateSsao(const SsaoOptions& options);

/**
 * @brief Check reflection tracing and output settings before they reach the GPU.
 * @param options User-supplied reflection controls.
 * @throws std::invalid_argument For invalid distances, opacity, scale, or output mode.
 */
void ValidateSsr(const SsrOptions& options);

/**
 * @brief Validate gains, pixel ratios and colors before publishing an outline effect.
 * @param options User-supplied outline controls.
 * @throws std::invalid_argument If an input is nonfinite or outside its allowed range.
 */
void ValidateOutline(const OutlineOptions& options);

/**
 * @brief Check that the requested number of samples has a reference jitter pattern.
 * @param samples Requested samples per render.
 * @throws std::invalid_argument If the sample count is invalid.
 */
void ValidateSceneSamples(unsigned samples);

/**
 * @brief Check sample divisor and outline strength ranges.
 * @param options Requested effect, or empty to allow ordinary rendering.
 * @throws std::invalid_argument If size or strength is unsupported.
 */
void ValidateRenderPixelated(const std::optional<RenderPixelatedOptions>& options);

}  // namespace Detail
}  // namespace XOS::Nerion

#endif  // NXR_RENDER_POSTPROCESS_EFFECT_VALIDATION_H
