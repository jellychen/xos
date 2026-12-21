/**
 * @file hdr-image.h
 * @brief Floating-point image pixels and ownership used by HDR consumers.
 */

#ifndef NXR_RENDER_CORE_HDR_IMAGE_H
#define NXR_RENDER_CORE_HDR_IMAGE_H

#include "pixel-size.h"

#include <memory>

namespace XOS::Nerion::Detail {

/**
 * @brief Store top-down RGB pixels together with their source dimensions.
 */
struct HdrImage {
    /**
     * @brief Pixel width and height from the decoder.
     */
    PixelSize size_;

    /**
     * @brief Three contiguous floating-point channels per pixel, using the decoder's ownership.
     */
    std::unique_ptr<float, void (*)(void*)> pixels_;
};

}  // namespace XOS::Nerion::Detail
#endif
