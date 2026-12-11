/**
 * @file image-filter.h
 * @brief Sampling choices for drawing images on a canvas.
 */

#ifndef XOS_PICASSO_IMAGES_IMAGE_FILTER_H
#define XOS_PICASSO_IMAGES_IMAGE_FILTER_H

namespace XOS::Picasso {

/**
 * @brief Resampling used under fractional positioning and transforms.
 */
enum class ImageFilter {
    /**
     * @brief Reads the pixel containing the sample position.
     */
    NEAREST,

    /**
     * @brief Interpolates the four neighboring premultiplied pixels.
     */
    BILINEAR,
};

/**
 * @brief Extends image patterns beyond their original pixel rectangle.
 */
enum class ImageExtend {
    /**
     * @brief Samples transparent black outside the source.
     */
    NONE,

    /**
     * @brief Continues the nearest edge pixel.
     */
    PAD,

    /**
     * @brief Repeats one image period in each direction.
     */
    REPEAT,

    /**
     * @brief Alternates normal and reflected copies on each axis.
     */
    REFLECT,
};

}

#endif
