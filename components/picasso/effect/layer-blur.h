/**
 * @file layer-blur.h
 * @brief Shared resolution and Gaussian selection for large foreground layers.
 */

#ifndef XOS_PICASSO_EFFECT_LAYER_BLUR_H
#define XOS_PICASSO_EFFECT_LAYER_BLUR_H

#include "gaussian-blur.h"

#include <optional>

namespace XOS::Picasso::Detail {

/**
 * @brief Describes a power-of-two image pyramid followed by a bounded Gaussian.
 * @details Each level stores premultiplied bytes. The final bilinear sample is
 * taken on the original layer grid before applying opacity or color adjustments.
 */
struct LayerBlur {
    /**
     * @brief Choose the reduction shared by CPU and device layer restores.
     * @param blur Borrowed foreground settings, or null for an unfiltered layer.
     * @param width Original crop width in pixels.
     * @param height Original crop height in pixels.
     * @return No plan for small, exact or strongly anisotropic kernels.
     */
    [[nodiscard]] static std::optional<LayerBlur>
    Resolve(const GaussianBlur* blur, int width, int height);

    /**
     * @brief Filter a CPU layer and expand it to its original dimensions.
     * @param image Original isolated image with no borrowed device resources.
     * @return Owned, tightly packed premultiplied pixels.
     * @throws std::bad_alloc If any intermediate cannot be allocated.
     */
    [[nodiscard]] std::unique_ptr<Image> Apply(const Image& image) const;

    /**
     * @brief Number of source pixels along each axis per final low-resolution sample.
     */
    int scale_;

    /**
     * @brief Normalized separable convolution with sigma at most four.
     */
    GaussianBlur kernel_;

    /**
     * @brief Replicate edges instead of extending with transparent black.
     */
    bool clamp_;
};

}

#endif
