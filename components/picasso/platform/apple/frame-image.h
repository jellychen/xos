/**
 * @file frame-image.h
 * @brief Core Graphics frame snapshots shared by Apple presentation adapters.
 */

#ifndef XOS_PICASSO_PLATFORM_APPLE_FRAME_IMAGE_H
#define XOS_PICASSO_PLATFORM_APPLE_FRAME_IMAGE_H

#include "../../images/image.h"

#include <CoreGraphics/CGImage.h>
#include <memory>
#include <type_traits>

namespace XOS::Picasso::Detail {

/**
 * @brief Owns a Core Graphics image until its presentation target retains it.
 */
using FrameImage = std::unique_ptr<std::remove_pointer_t<CGImageRef>, decltype(&CGImageRelease)>;

/**
 * @brief Copies a CPU frame for asynchronous display.
 * @param image Nonempty premultiplied raster.
 * @return Independent image in the sRGB color space.
 * @throws std::bad_alloc When the system cannot allocate the snapshot.
 * @throws std::length_error If the frame size exceeds the platform limit.
 */
[[nodiscard]] FrameImage CreateFrameImage(const Image& image);

}

#endif
