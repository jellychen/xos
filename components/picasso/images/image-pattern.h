/**
 * @file image-pattern.h
 * @brief Immutable retained source for image-pattern paints.
 */

#ifndef XOS_PICASSO_IMAGES_IMAGE_PATTERN_H
#define XOS_PICASSO_IMAGES_IMAGE_PATTERN_H

#include "image-sampler.h"

#include <algorithm>
#include <optional>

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
        const auto inverse = image_to_user_.FollowedBy(userToRaster).Inverse();
        if (!inverse) {
            return std::nullopt;
        }
        return ImageSampler(image_, *inverse, filter, extend_);
    }

private:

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
