/**
 * @file screen-space-validation.h
 * @brief Shared validation for scene and view screen lighting settings.
 */

#ifndef NXR_RENDER_POSTPROCESS_SCREEN_SPACE_VALIDATION_H
#define NXR_RENDER_POSTPROCESS_SCREEN_SPACE_VALIDATION_H

#include "screen-space-ambient-occlusion-options.h"
#include "screen-space-indirect-light-options.h"
#include "screen-space-reflection-options.h"

#include <cmath>
#include <optional>
#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Reject invalid trace ranges and blend weights before encoding GPU work.
 */
inline void Validate(const std::optional<ScreenSpaceReflectionOptions>& options) {
    if (options && (!std::isfinite(options->max_distance_) || options->max_distance_ <= 0 ||
                    !std::isfinite(options->thickness_) || options->thickness_ <= 0 ||
                    !std::isfinite(options->strength_) || options->strength_ < 0 ||
                    options->strength_ > 1 || options->max_steps_ < 8 || options->max_steps_ > 64 ||
                    (options->downsample_ != 1 && options->downsample_ != 2) ||
                    !std::isfinite(options->history_weight_) || options->history_weight_ < 0 ||
                    options->history_weight_ > 0.95f)) {
        throw std::invalid_argument(
            "Invalid screen-space reflection distance, thickness, strength, samples or history");
    }
}

/**
 * @brief Reject invalid diffuse trace ranges, strengths, and bounce budgets.
 */
inline void Validate(const std::optional<ScreenSpaceIndirectLightOptions>& options) {
    if (options && (!std::isfinite(options->max_distance_) || options->max_distance_ <= 0 ||
                    !std::isfinite(options->thickness_) || options->thickness_ <= 0 ||
                    !std::isfinite(options->strength_) || options->strength_ < 0 ||
                    !std::isfinite(options->history_weight_) || options->history_weight_ < 0 ||
                    options->history_weight_ > 0.95f || options->world_diffuse_bounces_ < 1 ||
                    options->world_diffuse_bounces_ > 3 ||
                    (options->downsample_ != 2 && options->downsample_ != 4))) {
        throw std::invalid_argument(
            "Invalid diffuse light distance, thickness, strength, history, downsampling or bounce "
            "count");
    }
}

/**
 * @brief Reject invalid AO radius, bias, and intensity.
 */
inline void Validate(const std::optional<ScreenSpaceAmbientOcclusionOptions>& options) {
    if (options &&
        (!std::isfinite(options->radius_) || options->radius_ <= 0 ||
         !std::isfinite(options->bias_) || options->bias_ < 0 ||
         options->bias_ >= options->radius_ || !std::isfinite(options->strength_) ||
         options->strength_ < 0 || (options->downsample_ != 2 && options->downsample_ != 4))) {
        throw std::invalid_argument(
            "Invalid screen-space ambient occlusion radius, bias, strength, or downsampling");
    }
}

}  // namespace XOS::Nerion::Detail
#endif
