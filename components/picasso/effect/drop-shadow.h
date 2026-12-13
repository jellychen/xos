/**
 * @file drop-shadow.h
 * @brief Offset and blurred image alpha rendered as a colored shadow.
 */

#ifndef XOS_PICASSO_EFFECT_DROP_SHADOW_H
#define XOS_PICASSO_EFFECT_DROP_SHADOW_H

#include "gaussian-blur.h"
#include "../geometry/point.h"

namespace XOS::Picasso {

namespace Xpu::Detail {
struct LayerEffects;
}

/**
 * @brief Draws a blurred alpha shadow, then draws the original source on top.
 */
class DropShadow {
public:

    /**
     * @brief Sets shadow offset, softness and color.
     * @param offset Offset from the source in output pixels.
     * @param sigma Blur standard deviation in pixels.
     * @param color Premultiplied shadow color.
     * @throws std::invalid_argument If the offset is nonfinite or sigma is invalid.
     */
    DropShadow(Point offset, double sigma, std::uint32_t color = 0x80000000);

    /**
     * @brief Renders the shadow and source on an equally sized transparent image.
     * @param source Image whose alpha supplies the shape of the shadow.
     * @return Owned image with the shadow clipped to the source dimensions.
     */
    [[nodiscard]] std::unique_ptr<Image> Apply(const Image& source) const;

private:

    friend struct Xpu::Detail::LayerEffects;

    /**
     * @brief Shadow displacement relative to the source, in pixels.
     */
    Point offset_;

    /**
     * @brief Blur applied to the translated shadow mask.
     */
    GaussianBlur blur_;

    /**
     * @brief Premultiplied ARGB color of the shadow.
     */
    std::uint32_t color_;
};

}

#endif
