/**
 * @file preview-image.h
 * @brief Decode workspace artwork for the list, inspector and version history.
 */

#ifndef APP_POCKET_FOLDER_INTERACTION_SHARED_PREVIEW_IMAGE_H
#define APP_POCKET_FOLDER_INTERACTION_SHARED_PREVIEW_IMAGE_H

#include <include/core/SkImage.h>
#include <include/core/SkColor.h>
#include <string_view>

namespace XOS::PocketFolder {

/**
 * @brief Decode one self-contained image on a preview worker.
 * @param bytes Borrowed encoded image, released after the call.
 * @param edge Longest output side in physical pixels.
 * @param dimensions Optional original image or SVG viewport dimensions.
 * @return Owned raster or null for unsupported, oversized or incomplete input.
 */
[[nodiscard]] sk_sp<SkImage>
DecodeArtwork(std::string_view bytes, int edge, SkISize* dimensions = nullptr);

/**
 * @brief Choose a contrasting backdrop for artwork with a transparent canvas.
 * @param image Decoded raster ready to display.
 * @return Light paper for dark marks on transparency, charcoal otherwise.
 */
[[nodiscard]] SkColor ArtworkBackdrop(const SkImage& image);

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_INTERACTION_SHARED_PREVIEW_IMAGE_H
