/**
 * @file image-pattern.h
 * @brief Immutable retained source for image-pattern paints.
 */

#ifndef XOS_PICASSO_IMAGES_IMAGE_PATTERN_H
#define XOS_PICASSO_IMAGES_IMAGE_PATTERN_H

#include "image-sampler.h"

#include <algorithm>
#include <optional>

namespace XOS::Picasso {
class Canvas;
}

namespace XOS::Picasso::Detail {

/**
 * @brief Owns image pixels and their placement for repeated transformed draws.
 */
class ImagePattern {
public:

    /**
     * @brief Copies the source once when the paint is configured.
     * @param image Source image in premultiplied format.
     * @param extend Extension rule for both axes.
     * @param imageToUser Image-to-user mapping.
     */
    ImagePattern(const Image& image, ImageExtend extend, const Affine& imageToUser)
        : image_(image.Width(), image.Height()), extend_(extend), image_to_user_(imageToUser) {
        image.CopyTo(image_);
    }

    /**
     * @brief Prepares a raster-local sampler for a placed draw.
     * @param userToRaster Placement of user coordinates on the active raster.
     * @param filter Sampling filter.
     * @return Prepared sampler or no value for singular placement.
     */
    [[nodiscard]] std::optional<ImageSampler> Sampler(
        const Affine& userToRaster,
        ImageFilter   filter) const noexcept {
        const auto inverse = SamplingTransform(userToRaster, filter);
        if (!inverse) {
            return std::nullopt;
        }
        return ImageSampler(image_, *inverse, filter, extend_, true);
    }

private:

    friend class Picasso::Canvas;

    /**
     * @brief Prepare the same pattern matrix for a host sampler and a hardware brush.
     * @param placement User-to-device map on the current attachment.
     * @param filter Nearest uses the float sample grid of the reference raster.
     * @return Device-to-pattern transform, or no value for singular geometry.
     */
    [[nodiscard]] std::optional<Affine> SamplingTransform(
        const Affine& placement,
        ImageFilter   filter) const noexcept {
        const auto matrix   = image_to_user_.FollowedBy(placement);
        const auto original = matrix.Inverse();
        if (original && filter == ImageFilter::NEAREST) {
            /*
             * Round before inversion. At integer texel edges rounding only
             * the inverse can select a different neighbor for the whole row.
             */
            const Affine grid{
                float(matrix.xx_),
                float(matrix.yx_),
                float(matrix.xy_),
                float(matrix.yy_),
                float(matrix.tx_),
                float(matrix.ty_)};
            if (const auto inverse = grid.Inverse()) {
                return inverse;
            }
        }
        return original;
    }

    /**
     * @brief Owned aligned image storage.
     */
    Image image_;

    /**
     * @brief Source behavior beyond the image bounds.
     */
    ImageExtend extend_;

    /**
     * @brief Mapping from source pixel edges to user coordinates.
     */
    Affine image_to_user_;
};

}

#endif
