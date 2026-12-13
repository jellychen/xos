/**
 * @file image-effects.cc
 * @brief Evaluates source effects while reusing owned pixels across stages.
 */

#include "image-effects.h"
#include "blur-workspace.h"

namespace XOS::Picasso {

/**
 * @brief Copy the color stage without combining matrices across quantization boundaries.
 * @param filter Straight RGBA transform.
 * @throws std::bad_alloc If the stage list cannot grow.
 */
void ImageEffects::Add(const ColorFilter& filter) {
    stages_.emplace_back(filter);
}

/**
 * @brief Retain Gaussian parameters without capturing caller workspace.
 * @param blur Filter in source pixels.
 * @throws std::bad_alloc If the stage list cannot grow.
 */
void ImageEffects::Add(const GaussianBlur& blur) {
    stages_.emplace_back(blur);
}

/**
 * @brief Retain the shadow placement and tint.
 * @param shadow Shadow composited underneath the current stage.
 * @throws std::bad_alloc If the stage list cannot grow.
 */
void ImageEffects::Add(const DropShadow& shadow) {
    stages_.emplace_back(shadow);
}

/**
 * @brief Run the first stage from the borrowed input and reuse owned intermediates thereafter.
 * @param source Unmodified input raster.
 * @return Owned image with the original dimensions.
 * @throws std::bad_alloc If pixel storage cannot be allocated.
 * @throws std::length_error If a shadow halo exceeds image limits.
 */
std::unique_ptr<Image> ImageEffects::Apply(const Image& source) const {
    /*
     * Never insert short-lived intermediate images in the mutable blur cache.
     * Separate calls own independent kernel scratch and can run concurrently.
     */
    std::unique_ptr<Image> result;
    BlurWorkspace          workspace;
    for (const auto& stage : stages_) {
        const Image& input = result ? *result : source;
        if (const auto* shadow = std::get_if<DropShadow>(&stage)) {
            result = shadow->Apply(input);
            continue;
        }
        if (!result) {
            result = std::make_unique<Image>(source.Width(), source.Height(), 0);
        }
        if (const auto* color = std::get_if<ColorFilter>(&stage)) {
            color->Apply(input, *result);
        } else {
            std::get<GaussianBlur>(stage).Apply(input, *result, workspace);
        }
    }
    if (!result) {
        result = std::make_unique<Image>(source.Width(), source.Height(), 0);
        source.CopyTo(*result);
    }
    return result;
}

}
