/**
 * @file image.h
 * @brief Native thumbnail decoding for formats supported by the host.
 */

#ifndef APP_POCKET_FOLDER_PLATFORM_IMAGE_H
#define APP_POCKET_FOLDER_PLATFORM_IMAGE_H

#include <include/core/SkImage.h>
#include <string_view>

namespace XOS::PocketFolder::Platform {

#ifdef __APPLE__
/**
 * @brief Downsample the first frame using ImageIO, applying the recorded orientation.
 * @param bytes Encoded image bytes borrowed during this call.
 * @param edge Longest side of the output raster.
 * @param dimensions Optional oriented source dimensions.
 * @return Owned raster or null when decoding is unavailable.
 */
[[nodiscard]] sk_sp<SkImage> ImageThumbnail(std::string_view bytes, int edge, SkISize* dimensions);
#endif

}  // namespace XOS::PocketFolder::Platform

#endif  // APP_POCKET_FOLDER_PLATFORM_IMAGE_H
