/**
 * @file image-sampler.h
 * @brief Internal affine image sampling for canvas draws.
 */

#ifndef XOS_PICASSO_IMAGES_IMAGE_SAMPLER_H
#define XOS_PICASSO_IMAGES_IMAGE_SAMPLER_H

#include "image-filter.h"
#include "image.h"
#include "../geometry/affine.h"

#include <optional>

namespace XOS::Picasso::Detail {

/**
 * @brief Samples a borrowed image using a device-to-image mapping.
 */
class ImageSampler {
public:

    /**
     * @brief Constructs a sampler for an immediate draw.
     * @param image Borrowed nonempty image.
     * @param deviceToImage Inverse mapping from device pixels to image coordinates.
     * @param filter Sampling rule.
     * @param extend Pattern behavior outside the source.
     * @param pattern Whether the source is a tiled brush rather than an alpha mask.
     */
    ImageSampler(
        const Image&               image,
        const Affine&              deviceToImage,
        ImageFilter                filter,
        std::optional<ImageExtend> extend  = std::nullopt,
        bool                       pattern = false) noexcept;

    /**
     * @brief Samples the image using its configured edge extension.
     * @param point Sample position in device pixels.
     * @return Premultiplied ARGB color.
     */
    [[nodiscard]] std::uint32_t Sample(Point point) const noexcept;

private:

    /**
     * @brief Source image borrowed for the lifetime of this sampler.
     */
    const Image& image_;

    /**
     * @brief Affine mapping from device pixel centers to source coordinates.
     */
    Affine device_to_image_;

    /**
     * @brief Sampling strategy used at transformed source coordinates.
     */
    ImageFilter filter_;

    /**
     * @brief Behavior of image samples beyond the source.
     */
    std::optional<ImageExtend> extend_;

    /**
     * @brief Use the brush coordinate grid and interpolation precision.
     */
    bool pattern_;
};

}

#endif
