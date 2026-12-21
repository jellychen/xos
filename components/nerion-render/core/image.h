/**
 * @file image.h
 * @brief CPU image in tightly packed, top-down RGBA8. Texture inputs use straight alpha.
 */

#ifndef NXR_RENDER_CORE_IMAGE_H
#define NXR_RENDER_CORE_IMAGE_H

#include "pixel-size.h"

#include <cstdint>
#include <vector>

namespace XOS::Nerion {

/**
 * @brief CPU image in tightly packed, top-down RGBA8. Texture inputs use straight alpha.
 */
struct Image {
    /**
     * @brief Number of columns and rows.
     */
    PixelSize size_;

    /**
     * @brief Consecutive RGBA bytes, top row first.
     */
    std::vector<std::uint8_t> pixels_;
};

}  // namespace XOS::Nerion
#endif
